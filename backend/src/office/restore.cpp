#include "ansekai/office/restore.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/db/migrations.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/office/round.hpp"
#include "ansekai/site/secrets.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Transaction;
using json = nlohmann::json;
namespace papers = ansekai::office::papers;
namespace round_ = ansekai::office::round;

/**
 * Constants
 */
constexpr std::size_t kMaxFile = 64 * 1024 * 1024; // Bytes, a list of a day is some kilobytes
constexpr std::chrono::minutes kMigrationsWait(30);
constexpr int kStopTries = 20;                     // Quarter seconds a server that was just stopped has to let go of the database
constexpr std::size_t kSecretBytes = 24;           // Of the key of the network, and the next one of gossip, as network.cpp makes them
constexpr std::size_t kGossipKeyBytes = 32;

namespace
{
    std::string text(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<int64_t> whole(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    std::string read_file(const std::filesystem::path &path, bool needed)
    {
        std::error_code error;
        auto size = std::filesystem::file_size(path, error);
        std::ifstream file(path, std::ios::binary);

        if (error || !file || size > kMaxFile)
        {
            if (needed)
            {
                throw std::runtime_error(path.string() + " can't be read. The folder and its files are for root and the group ansekai: chown root:ansekai, chmod 750 and 640");
            }

            return "";
        }

        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    Database &open_database(const ansekai::core::Config &config)
    {
        ansekai::db::configure(config.database_url, std::chrono::seconds(config.database_timeout_seconds));
        ansekai::db::wait_for_database(std::chrono::seconds(config.database_wait_seconds));
        ansekai::site::secrets::configure(config.secret_key_path);
        papers::configure(config);

        return ansekai::db::thread_connection();
    }

    // Two that write at once would mix what was before the copy with what comes after it
    void check_stopped(Database &database)
    {
        for (int attempt = 0; attempt < kStopTries; attempt++)
        {
            if (database.query("SELECT 1 FROM pg_stat_activity WHERE datname = current_database() AND usename = current_user AND pid <> pg_backend_pid() AND backend_type = 'client backend' LIMIT 1").empty())
            {
                return;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }

        throw std::runtime_error("something is still connected to this database, stop the server first: systemctl stop ansekai-backend");
    }

    // Servers that were taken out since the copy are out here as well, before the new keys are made: each of them still has its secret and would ask for them
    void take_out(Database &database, const json &restore, const std::string &own, json &did)
    {
        json out = json::array();

        for (const json &name : restore.contains("out") && restore["out"].is_array() ? restore["out"] : json::array())
        {
            std::string server = name.is_string() ? name.get<std::string>() : "";

            if (server.empty() || server.size() > 253 || server == own)
            {
                continue;
            }

            database.query("WITH gone AS (DELETE FROM network_members WHERE name = $1 RETURNING certificate) INSERT INTO network_removed (name, member_key) "
                           "SELECT $1, COALESCE((SELECT NULLIF(certificate, '')::jsonb ->> 'key' FROM gone), '') ON CONFLICT DO NOTHING",
                           {server});
            out.push_back(server);
        }

        if (!out.empty())
        {
            did.push_back({{"kind", "out"}, {"servers", out}});
        }
    }

    // Everything that opens an account without its password
    void sign_out(Database &database, json &did)
    {
        for (const char *table : {"sessions", "login_devices", "second_factor_tickets", "email_codes", "admin_confirms", "deploy_keys", "oauth_tokens", "oauth_codes", "oauth_requests", "oauth_grants",
                                  "telegram_codes"})
        {
            database.query("DELETE FROM " + std::string(table));
        }

        database.query("UPDATE users SET access_epoch = access_epoch + 1");
        did.push_back({{"kind", "signed_out"}});
    }

    // How old the copy is, for what nobody but the owner can know: whoever was deleted since is in the database again
    json age_of(const char *kind, int64_t copy_at)
    {
        int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

        return {{"kind", kind}, {"copyAt", copy_at}, {"days", std::max<int64_t>(0, now - copy_at) / (24 * 60 * 60)}};
    }

    void bring_main_back(Database &database, const json &restore, const std::filesystem::path &folder, json &did, json &by_hand)
    {
        const std::string own = *database.query("SELECT node_name FROM site_settings").front()[0];
        const std::string paper = read_file(folder / "paper.json", papers::has_root_key());
        int64_t copy_at = whole(restore, "copyAt").value_or(0);
        auto trim = [](std::string text) { std::erase_if(text, [](char letter) { return letter == '\n' || letter == '\r' || letter == ' '; }); return text; };

        if (copy_at <= 0)
        {
            throw std::runtime_error("restore.json doesn't say when the copy was made");
        }

        if (!paper.empty())
        {
            std::string signature;

            for (unsigned char byte : read_file(folder / "paper.json.sig", true))
            {
                signature += std::format("{:02x}", byte);
            }

            papers::take(database, paper, signature, trim(read_file(folder / "paper.key", true)));
        }
        else
        {
            // Nobody made a root key for this network. The number goes up all the same, only no other server can be told of it
            database.query("UPDATE office.here SET number = number + 2");

            if (!database.query("SELECT 1 FROM network_members WHERE role = 'node' LIMIT 1").empty())
            {
                by_hand.push_back({{"kind", "no_paper"}});
            }
        }

        did.push_back({{"kind", "number"}, {"number", ansekai::office::number(database)}});
        take_out(database, restore, own, did);

        // New keys, and a new pair for this server at its next start: whoever has an older copy has the ones of before. Without a paper the old machine has only the
        // pair to know this one by (network/life.cpp), so that one stays. The codes for new servers end too, one of them may have been used since
        database.query("UPDATE site_settings SET gossip_key = $1, network_secret = $2, member_private = CASE WHEN $3 THEN '' ELSE member_private END, "
                       "member_public = CASE WHEN $3 THEN '' ELSE member_public END",
                       {ansekai::site::secrets::seal(ansekai::auth::random_token(kGossipKeyBytes)), ansekai::site::secrets::seal(ansekai::auth::random_token(kSecretBytes)), paper.empty() ? "f" : "t"});
        database.query("DELETE FROM network_invites WHERE used_at IS NULL");
        did.push_back({{"kind", "keys"}});

        // The rollouts of then name releases the nodes may be past
        database.query("UPDATE rollouts SET state = 'replaced', finished_at = COALESCE(finished_at, now()) WHERE state IN ('running', 'paused', 'failed')");

        // The time between the last moment somebody heard the main and now was an outage, the one before that wasn't
        if (auto heard = whole(restore, "heardAt"))
        {
            database.query("UPDATE site_settings SET status_checked_at = GREATEST(status_checked_at, to_timestamp(LEAST(extract(epoch FROM now())::bigint, $1::bigint)))", {std::to_string(*heard)});
        }

        int64_t mails = round_::catch_up_since(database, copy_at);

        did.push_back({{"kind", "mails"}, {"count", mails}});
        did.push_back({{"kind", "held"}});

        if (restore.value("signOut", json(false)) == json(true))
        {
            sign_out(database, did);
        }
        else
        {
            by_hand.push_back({{"kind", "sessions"}});
        }

        // No other server can name them: it has the games of an account whether that is closed or not
        by_hand.push_back(age_of("closed", copy_at));

        // A file of this machine from before counts what it did with money, this database isn't older than that anymore
        papers::take_money(database);
        database.query("INSERT INTO office.parts (part, state, lines) VALUES ('start', 'done', $1::jsonb) ON CONFLICT (part, server) DO UPDATE SET lines = EXCLUDED.lines, changed_at = now()",
                       {json(did).dump()});
    }

    void bring_node_back(Database &database, const json &restore, bool moved, json &did, json &by_hand)
    {
        // Nothing went out between the copy and now when the server was stopped before it, what waits there still has to
        int64_t mails = round_::renew_numbers(database, !moved);
        int64_t copy_at = whole(restore, "copyAt").value_or(0);

        database.query("UPDATE office.here SET came_back = $1, copy_at = $1", {std::to_string(copy_at)});

        if (!moved)
        {
            did.push_back({{"kind", "mails"}, {"count", mails}});
        }

        did.push_back({{"kind", "came_back"}});

        if (!moved)
        {
            by_hand.push_back(age_of("players", copy_at));
        }

        // Somebody was in the old machine. He is this server for the others as long as its keys are good, so it has none any more and waits for a code of the admin, who
        // makes the main forget the old ones with it
        if (restore.value("signOut", json(false)) == json(true))
        {
            sign_out(database, did);
            database.query("UPDATE site_settings SET setup_done = false, network_secret = '', gossip_key = '', certificate = '', member_secret = '', member_private = '', member_public = ''");
            by_hand.push_back({{"kind", "joins"}});
        }
    }

    // --- the gap

    // What a line of the list is about, in words for a terminal: whoever wrote the file may have been anybody, so nothing in it moves the cursor
    std::string plain(const std::string &said)
    {
        std::string shown;

        for (char letter : ansekai::core::start_of(said, 200))
        {
            shown += letter >= ' ' && letter <= '~' ? letter : '?';
        }

        return shown;
    }

    std::string moment(int64_t seconds)
    {
        return seconds > 0 && seconds < 32'503'680'000 ? std::format("{:%Y-%m-%d %H:%M:%S} UTC", std::chrono::sys_seconds(std::chrono::seconds(seconds))) : "?";
    }

    json list_gap(Database &database)
    {
        auto copy = database.query("SELECT max((body::jsonb ->> 'copyAt')::bigint) FROM office.papers WHERE private_key = '' AND number = (SELECT max(number) FROM office.papers)").front()[0];
        const std::string own = *database.query("SELECT node_name FROM site_settings").front()[0];

        if (!copy)
        {
            throw std::runtime_error("this server knows of no other main, so there is no gap. It hears of it when it starts and another server answers");
        }

        json lines = json::array();
        auto add = [&](const char *what, const char *sql, const std::vector<const char *> &fields, bool named = false)
        {
            for (const auto &row : named ? database.query(sql, {*copy, own}) : database.query(sql, {*copy}))
            {
                json line = {{"what", what}, {"at", std::stoll(*row[0])}};

                for (std::size_t index = 0; index < fields.size(); index++)
                {
                    line[fields[index]] = row[index + 1] ? json(*row[index + 1]) : json(nullptr);
                }

                lines.push_back(line);
            }
        };

        add("account", "SELECT extract(epoch FROM created_at)::bigint, id, email, display_name, username FROM users WHERE created_at > to_timestamp($1::bigint) AND email IS NOT NULL ORDER BY 1",
            {"id", "email", "displayName", "username"});
        add("held", "SELECT COALESCE(extract(epoch FROM status_until)::bigint, 0), id, email, status, status_reason FROM users WHERE status <> 'active' AND (status_until IS NULL OR status_until > now()) "
                    "AND $1 <> '' ORDER BY email",
            {"id", "email", "status", "reason"});
        add("game", "SELECT extract(epoch FROM g.created_at)::bigint, g.id, g.name, g.api_key, g.region, g.owner_id, u.email FROM games g JOIN users u ON u.id = g.owner_id "
                    "WHERE g.created_at > to_timestamp($1::bigint) AND g.home = $2 AND g.deleted_at IS NULL AND g.state = 'ready' ORDER BY 1",
            {"id", "name", "key", "region", "owner", "email"}, true);
        add("gift", "SELECT extract(epoch FROM p.created_at)::bigint, p.user_id, u.email, p.plan, floor(extract(epoch FROM p.ends_at)) "
                    "FROM plan_gifts p JOIN users u ON u.id = p.user_id WHERE p.created_at > to_timestamp($1::bigint) AND p.ends_at > now() ORDER BY 1",
            {"id", "email", "plan", "endsAt"});
        // Balance of a game jam, no list of Paddle has it
        add("balance", "SELECT extract(epoch FROM e.created_at)::bigint, e.user_id, u.email, e.cents, e.source FROM balance_entries e JOIN users u ON u.id = e.user_id "
                       "WHERE e.created_at > to_timestamp($1::bigint) AND e.kind = 'gift' ORDER BY 1",
            {"id", "email", "cents", "source"});
        // What an account may spend above its plan, nobody writes down when that was lowered
        add("limit", "SELECT extract(epoch FROM now())::bigint, u.id, u.email, u.overage_limit_cents FROM users u WHERE u.email IS NOT NULL AND $1 <> '' "
                     "AND (u.overage_limit_cents > 0 OR EXISTS (SELECT 1 FROM billing_subscriptions s WHERE s.user_id = u.id)) ORDER BY u.email",
            {"id", "email", "cents"});
        add("players", "SELECT max(extract(epoch FROM p.created_at))::bigint, g.id, g.name, u.email, count(*)::text FROM players p JOIN games g ON g.id = p.game_id JOIN users u ON u.id = g.owner_id "
                       "WHERE p.created_at > to_timestamp($1::bigint) AND g.home = $2 GROUP BY g.id, g.name, u.email ORDER BY count(*) DESC",
            {"id", "name", "email", "count"}, true);

        // Who was there before the copy and is there now: whoever is missing in it was closed since
        json accounts = json::array();

        for (const auto &row : database.query("SELECT id FROM users WHERE created_at <= to_timestamp($1::bigint)", {*copy}))
        {
            accounts.push_back(*row[0]);
        }

        return {{"gap", "ansekai"}, {"name", own}, {"copyAt", std::stoll(*copy)}, {"lines", lines}, {"accounts", accounts}};
    }

    // The amount of a line, nothing when it is none
    std::optional<int64_t> cents_of(const json &line)
    {
        std::string said = text(line, "cents");
        int64_t cents = 0;

        return !said.empty() && std::from_chars(said.data(), said.data() + said.size(), cents).ptr == said.data() + said.size() && cents >= 0 ? std::optional(cents) : std::nullopt;
    }

    std::string dollars(const json &line)
    {
        return std::format("{:.2f}", static_cast<double>(cents_of(line).value_or(0)) / 100.0);
    }

    std::string says(const json &line)
    {
        std::string what = text(line, "what");
        std::string at = moment(whole(line, "at").value_or(0));

        if (what == "account")
        {
            return "account " + text(line, "email") + ", made " + at;
        }

        if (what == "held")
        {
            return "account " + text(line, "email") + " is " + text(line, "status") + " until " + (whole(line, "at").value_or(0) == 0 ? "somebody lets it go" : at);
        }

        if (what == "game")
        {
            return "game " + text(line, "name") + " of " + text(line, "email") + ", made " + at + ", without its players and files";
        }

        if (what == "gift")
        {
            return "plan " + text(line, "plan") + " given to " + text(line, "email") + " at " + at;
        }

        if (what == "balance")
        {
            return "balance of $" + dollars(line) + " given to " + text(line, "email") + " at " + at;
        }

        if (what == "limit")
        {
            return "account " + text(line, "email") + " may spend $" + dollars(line) + " above its plan, here it is more";
        }

        return what == "players" ? text(line, "count") + " new players of the game " + text(line, "name") + " of " + text(line, "email") + ", only on that machine" : "a line this build doesn't know";
    }

    // Is there anything of a line that isn't here
    bool is_missing(Database &database, const json &line)
    {
        std::string what = text(line, "what");
        std::string id = ansekai::db::id(text(line, "id"));

        if (what == "account")
        {
            return database.query("SELECT 1 FROM users WHERE id = $1 OR lower(email) = lower($2)", {id, text(line, "email")}).empty();
        }

        if (what == "held")
        {
            return !database.query("SELECT 1 FROM users WHERE id = $1 AND (status = 'active' OR status_until <= now())", {id}).empty();
        }

        if (what == "game")
        {
            return database.query("SELECT 1 FROM games WHERE id = $1", {id}).empty();
        }

        if (what == "gift")
        {
            return database.query("SELECT 1 FROM plan_gifts WHERE user_id = $1 AND plan = $2 AND floor(extract(epoch FROM ends_at))::text = $3", {id, text(line, "plan"), text(line, "endsAt")}).empty();
        }

        if (what == "balance")
        {
            return database.query("SELECT 1 FROM balance_entries WHERE source = $1", {text(line, "source")}).empty();
        }

        if (what == "limit")
        {
            return cents_of(line) && !database.query("SELECT 1 FROM users WHERE id = $1 AND overage_limit_cents > $2::bigint", {id, std::to_string(*cents_of(line))}).empty();
        }

        return true;
    }

    // Accounts of before the copy that aren't on that machine any more. Only shown: who wrote the list may have left out whom he wanted to
    void print_closed(Database &database, const json &list)
    {
        std::set<std::string> there;

        if (!list.contains("accounts") || !list["accounts"].is_array())
        {
            return;
        }

        for (const json &id : list["accounts"])
        {
            there.insert(id.is_string() ? id.get<std::string>() : "");
        }

        for (const auto &row : database.query("SELECT id, COALESCE(NULLIF(email, ''), username, '') FROM users WHERE created_at <= to_timestamp($1::bigint) ORDER BY 2",
                                              {std::to_string(std::clamp<int64_t>(whole(list, "copyAt").value_or(0), 0, 32'503'680'000))}))
        {
            if (!there.contains(*row[0]))
            {
                std::cout << "   -  account " << plain(*row[1]) << " isn't on that machine any more, its owner may have closed it after the copy" << std::endl;
            }
        }
    }

    // One line. Gives why it can't be taken, empty when it was
    std::string take_line(Database &database, const json &line)
    {
        std::string what = text(line, "what");
        std::string id = text(line, "id");
        std::string at = std::to_string(std::max<int64_t>(whole(line, "at").value_or(0), 0));

        if (!ansekai::core::is_uuid(id))
        {
            return "it has no id";
        }

        if (what == "account")
        {
            std::string email = text(line, "email");

            // Without its password: whoever has the inbox makes a new one, and nobody else gets in with what the machine of before says
            return email.find('@') == std::string::npos || email.size() > 254 ||
                           database.query("INSERT INTO users (id, email, display_name, username, created_at) SELECT $1, $2, $3, (SELECT NULLIF($4, '') WHERE NOT EXISTS (SELECT 1 FROM users WHERE username = $4)), "
                                          "LEAST(now(), to_timestamp($5::bigint)) WHERE NOT EXISTS (SELECT 1 FROM users WHERE id = $1 OR lower(email) = lower($2)) RETURNING 1",
                                          {id, email, ansekai::core::start_of(text(line, "displayName"), 200), ansekai::core::start_of(text(line, "username"), 64), at})
                               .empty()
                       ? "somebody has that email here"
                       : "";
        }

        if (what == "game")
        {
            return !ansekai::core::is_uuid(text(line, "owner")) || text(line, "key").size() < 16 ||
                           database.query("INSERT INTO games (id, owner_id, name, api_key, home, region, created_at) SELECT $1, u.id, $3, $4, s.node_name, s.region, LEAST(now(), to_timestamp($5::bigint)) "
                                          "FROM users u, site_settings s WHERE u.id = $2 AND NOT EXISTS (SELECT 1 FROM games WHERE id = $1 OR api_key = $4 "
                                          "OR (owner_id = $2 AND lower(name) = lower($3) AND deleted_at IS NULL)) RETURNING 1",
                                          {id, text(line, "owner"), ansekai::core::start_of(text(line, "name"), 100), ansekai::core::start_of(text(line, "key"), 128), at})
                               .empty()
                       ? "its owner isn't here, or has a game of that name"
                       : "";
        }

        // Only ever less: a card is charged for no more than its owner allowed on either machine
        if (what == "limit")
        {
            return !cents_of(line) || database.query("UPDATE users SET overage_limit_cents = $2::bigint WHERE id = $1 AND overage_limit_cents > $2::bigint RETURNING 1", {id, std::to_string(*cents_of(line))}).empty()
                       ? "it isn't lower there"
                       : "";
        }

        // A hold stops what runs and a plan starts it, the running server does both
        return what == "held" || what == "gift" ? "do it on the page Users of the admin side" : "it can't be taken over";
    }

    std::set<std::size_t> numbers_in(const std::string &lines, std::size_t most)
    {
        std::set<std::size_t> numbers;

        for (std::size_t start = 0; start < lines.size();)
        {
            std::size_t end = std::min(lines.find(',', start), lines.size());
            std::size_t number = 0;

            if (std::from_chars(lines.data() + start, lines.data() + end, number).ptr != lines.data() + end || number == 0 || number > most)
            {
                throw std::runtime_error("the lines are numbers of the list, like 1,4");
            }

            numbers.insert(number);
            start = end + 1;
        }

        return numbers;
    }
} // namespace

/**
 * Before the first start
 */
int ansekai::office::restore::after(const core::Config &config, const std::string &migrations)
{
    try
    {
        std::filesystem::path folder = std::filesystem::path(config.root_path) / "restoring";
        json restore = ansekai::core::parse_json(read_file(folder / "restore.json", true));
        std::string kind = text(restore, "kind");
        Database &database = open_database(config);

        if (kind != "main" && kind != "node" && kind != "move")
        {
            throw std::runtime_error("restore.json names no kind of restore this build knows");
        }

        check_stopped(database);
        ansekai::db::run_migrations(database, migrations, kMigrationsWait);
        ansekai::site::secrets::seal_stored(database); // It throws when the key file isn't the one of this copy

        // One that waits to join again was made ready by a run before this one
        auto rows = database.query("SELECT role, node_name FROM site_settings WHERE setup_done OR (SELECT restored <> '' FROM office.here)");

        if (rows.empty())
        {
            throw std::runtime_error("this is the database of a server that was never set up");
        }

        const auto &self = rows.front();

        if (*self[0] != (kind == "main" ? "main" : "node") || *self[1] != text(restore, "name"))
        {
            throw std::runtime_error(std::format("this is the database of the {} {}, and restore.json says {} {}", *self[0], *self[1], kind, plain(text(restore, "name"))));
        }

        json did = json::array();
        json by_hand = json::array();
        auto at = whole(restore, "at");
        std::string mark = text(restore, "name") + " " + std::to_string(whole(restore, "copy").value_or(0)) + " " + ansekai::auth::sha256_hex(read_file(folder / "paper.json", false));

        {
            Transaction transaction(database);

            // What a run of before did stays: the restore goes on where it was cut
            if (database.query("UPDATE office.here SET restored = $1 WHERE restored <> $1 RETURNING 1", {mark}).empty())
            {
                did.push_back({{"kind", "before"}});
            }
            else
            {
                kind == "main" ? bring_main_back(database, restore, folder, did, by_hand) : bring_node_back(database, restore, kind == "move", did, by_hand);

                // From here on this machine is the later life of the server: one of before that gets its power back hears that at its own name and stops
                database.query("UPDATE site_settings SET life = GREATEST(life + 1, COALESCE($1::bigint, extract(epoch FROM now())::bigint))",
                               {at ? ansekai::db::Value(std::to_string(*at)) : ansekai::db::Value()});
            }

            transaction.commit();
        }

        std::cout << json{{"ok", true}, {"did", did}, {"byHand", by_hand}}.dump() << std::endl;

        return 0;
    }
    catch (const std::exception &error)
    {
        std::cout << json{{"ok", false}, {"why", error.what()}}.dump(-1, ' ', false, json::error_handler_t::replace) << std::endl;

        return 1;
    }
}

/**
 * What only the machine of before has
 */
int ansekai::office::restore::gap(const core::Config &config, const std::string &file, const std::string &lines)
{
    try
    {
        Database &database = open_database(config);

        if (file.empty())
        {
            std::cout << list_gap(database).dump(-1, ' ', false, json::error_handler_t::replace) << std::endl;

            return 0;
        }

        json list = ansekai::core::parse_json(read_file(file, true));

        if (text(list, "gap") != "ansekai" || !list.contains("lines") || !list["lines"].is_array())
        {
            throw std::runtime_error(file + " is no list of ansekai --gap");
        }

        auto wanted = numbers_in(lines, list["lines"].size());
        bool taken = false;

        for (std::size_t index = 0; index < list["lines"].size(); index++)
        {
            const json &line = list["lines"][index];
            bool named = wanted.contains(index + 1);

            if (lines.empty())
            {
                if (is_missing(database, line))
                {
                    std::cout << std::format("{:>4}  {}", index + 1, plain(says(line))) << std::endl;
                }

                continue;
            }

            if (!named)
            {
                continue;
            }

            std::string why = take_line(database, line);

            taken = taken || why.empty();
            std::cout << std::format("{:>4}  {}: {}", index + 1, why.empty() ? "taken over" : "left", why.empty() ? plain(says(line)) : why) << std::endl;
        }

        if (lines.empty())
        {
            print_closed(database, list);
        }

        // What Paddle knows of an account that came back has a place now
        if (taken)
        {
            round_::again(database);
        }

        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "no list: " << error.what() << std::endl;

        return 1;
    }
}
