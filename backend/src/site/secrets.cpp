#include "ansekai/site/secrets.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"

#include <fcntl.h>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string_view>

using json = nlohmann::json;

namespace
{
    constexpr std::string_view kPrefix = "enc1:";
    constexpr std::size_t kKeyLetters = 64;
    // The settings of the alerts that are secrets
    constexpr std::array<std::string_view, 2> kAlertSecrets{"telegramToken", "discordWebhook"};

    std::mutex mutex;
    std::string key; // Empty while the server has none

    constexpr std::array<const char *, 6> kColumns{"network_secret", "gossip_key", "ticket_private", "member_secret", "member_private", "scylla_password"};

    bool locked(std::string_view value)
    {
        return value.starts_with(kPrefix);
    }

    std::string current_key()
    {
        std::scoped_lock lock(mutex);

        return key;
    }

    // Change the secrets of the alerts with one function, a text that isn't JSON stays as it is
    std::string map_alerts(const std::string &alerts, std::string (*change)(std::string_view))
    {
        json read = ansekai::core::parse_json(alerts);

        if (!read.is_object())
        {
            return alerts;
        }

        for (auto name : kAlertSecrets)
        {
            auto found = read.find(std::string(name));

            if (found != read.end() && found->is_string())
            {
                *found = change(found->get<std::string>());
            }
        }

        return read.dump();
    }

    // Update a column that only the main or only a node has
    void seal_column(ansekai::db::Database &database, const char *column)
    {
        auto rows = database.query(std::string("SELECT ") + column + " FROM site_settings");

        if (rows.empty() || !rows.front()[0] || rows.front()[0]->empty() || locked(*rows.front()[0]))
        {
            return;
        }

        database.query(std::string("UPDATE site_settings SET ") + column + " = $1", {ansekai::site::secrets::seal(*rows.front()[0])});
    }
} // namespace

/**
 * Read the key file, make it when it isn't there
 */
void ansekai::site::secrets::configure(const std::string &key_path)
{
    std::string found;

    if (std::ifstream file(key_path); file)
    {
        file >> found;
    }
    else if (!key_path.empty())
    {
        // The first start of a server from before the lock. The file is for its owner alone
        std::string made = ansekai::auth::random_token(kKeyLetters / 2);
        int descriptor = ::open(key_path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0640);

        if (descriptor >= 0)
        {
            bool written = ::write(descriptor, (made + "\n").data(), made.size() + 1) == static_cast<ssize_t>(made.size() + 1);

            ::close(descriptor);

            if (written)
            {
                found = made;
            }
            else
            {
                std::filesystem::remove(key_path);
            }
        }
    }

    if (found.size() != kKeyLetters)
    {
        std::cerr << "no secret key in " << key_path << ": the secrets of site_settings stay as plain text, install.sh makes this file" << std::endl;

        return;
    }

    std::scoped_lock lock(mutex);

    key = found;
}

/**
 * Lock a value for the database
 */
std::string ansekai::site::secrets::seal(std::string_view value)
{
    std::string held = current_key();

    if (value.empty() || locked(value) || held.empty())
    {
        return std::string(value);
    }

    return std::string(kPrefix) + ansekai::auth::encrypt_text(held, value);
}

/**
 * A key for one purpose
 */
std::string ansekai::site::secrets::derived(std::string_view purpose)
{
    std::string held = current_key();

    return held.empty() ? "" : ansekai::auth::hmac_sha256_hex(held, "ansekai key for\n" + std::string(purpose));
}

/**
 * Open a value from the database
 */
std::string ansekai::site::secrets::open(std::string_view value)
{
    if (!locked(value))
    {
        return std::string(value);
    }

    auto opened = ansekai::auth::decrypt_text(current_key(), value.substr(kPrefix.size()));

    if (!opened)
    {
        std::cerr << "a secret of site_settings can't be opened: the key in the secret key file isn't the one that locked it" << std::endl;

        return "";
    }

    return *opened;
}

/**
 * Lock the secrets of the alerts
 */
std::string ansekai::site::secrets::seal_alerts(const std::string &alerts)
{
    return map_alerts(alerts, [](std::string_view value) { return ansekai::site::secrets::seal(value); });
}

/**
 * Open the secrets of the alerts
 */
std::string ansekai::site::secrets::open_alerts(const std::string &alerts)
{
    return map_alerts(alerts, [](std::string_view value) { return ansekai::site::secrets::open(value); });
}

/**
 * Lock every secret that is still plain in the database
 */
void ansekai::site::secrets::seal_stored(db::Database &database)
{
    // A locked secret this server can't open would read as empty, and the start makes a new ticket or member key for an empty one: the old one would be
    // gone for good and the network with it. Without the right key file the server doesn't start
    for (const char *column : kColumns)
    {
        auto rows = database.query(std::string("SELECT ") + column + " FROM site_settings");

        if (!rows.empty() && rows.front()[0] && locked(*rows.front()[0]) && !ansekai::auth::decrypt_text(current_key(), rows.front()[0]->substr(kPrefix.size())))
        {
            throw std::runtime_error(std::string(column) + " of site_settings is locked with another key than the one in the secret key file, put the right file back");
        }
    }

    // The secrets of nodes and admins too: a server that can't open them would refuse its own nodes and its own admin
    for (const char *query : {"SELECT secret FROM network_members WHERE secret LIKE 'enc1:%' LIMIT 1", "SELECT totp_secret FROM users WHERE totp_secret LIKE 'enc1:%' LIMIT 1"})
    {
        auto rows = database.query(query);

        if (!rows.empty() && !ansekai::auth::decrypt_text(current_key(), rows.front()[0]->substr(kPrefix.size())))
        {
            throw std::runtime_error("the secrets of the nodes or the admins are locked with another key than the one in the secret key file, put the right file back");
        }
    }

    if (current_key().empty())
    {
        return;
    }

    for (const char *column : kColumns)
    {
        seal_column(database, column);
    }

    // The secrets the main keeps for each node, and the authenticator secrets of admins
    for (const auto &row : database.query("SELECT name, secret FROM network_members WHERE secret <> '' AND secret NOT LIKE 'enc1:%'"))
    {
        database.query("UPDATE network_members SET secret = $1 WHERE name = $2", {seal(*row[1]), *row[0]});
    }

    for (const char *column : {"totp_secret", "totp_pending"})
    {
        for (const auto &row : database.query(std::format("SELECT id::text, {0} FROM users WHERE {0} IS NOT NULL AND {0} NOT LIKE 'enc1:%'", column)))
        {
            database.query(std::format("UPDATE users SET {} = $1 WHERE id = $2", column), {seal(*row[1]), *row[0]});
        }
    }

    auto rows = database.query("SELECT alerts::text FROM site_settings");

    if (!rows.empty() && rows.front()[0])
    {
        std::string sealed = seal_alerts(*rows.front()[0]);

        if (ansekai::core::parse_json(sealed) != ansekai::core::parse_json(*rows.front()[0]))
        {
            database.query("UPDATE site_settings SET alerts = $1::jsonb", {sealed});
        }
    }
}
