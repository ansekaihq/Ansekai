#include "ansekai/network/network.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/billing/counted.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/sockets.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/scylla/scylla.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <netdb.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <sstream>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::core::Config;
using ansekai::db::Database;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kKeyPrefix = "ansekai-net:"; // ansekai-net:<id>:<secret>, what members show when they ask for a release
constexpr std::string_view kInvitePrefix = "ansekai-join:"; // ansekai-join:<id>:<secret>:<public key of the main>:<address of the main>
constexpr std::size_t kInviteBytes = 32;
constexpr std::string_view kInviteLife = "1 hour";
constexpr int kMaxInvites = 20; // Codes that wait for their server
constexpr std::size_t kMaxLogin = 200; // Letters of a name or a password of ScyllaDB
constexpr std::size_t kMostRests = 50; // Games and accounts a server tells the admin of
constexpr std::size_t kIdBytes = 6;                      // 12 letters of hex
constexpr std::size_t kSecretBytes = 24;                 // 48 letters of hex
constexpr std::size_t kGossipKeyBytes = 32;
constexpr std::size_t kMaxRegion = 40;
constexpr std::size_t kTicketKeySize = 64; // An Ed25519 public key as hex
constexpr std::size_t kMemberSecretBytes = 32;
constexpr std::string_view kCertificatePrefix = "ansekai-member";
constexpr int64_t kMaxProofAge = 60; // Seconds, a proof of a member is good for this long
constexpr const char *kDefaultRegion = "Default";
constexpr std::size_t kMaxName = 253;                    // The longest domain
constexpr long kTimeoutSeconds = 10;
constexpr std::chrono::seconds kLookupTimeout(3);       // For the addresses of all members together
constexpr std::chrono::minutes kKeepAddress(10);         // An address a name no longer points to stays open this long, some names give their addresses in turns
constexpr int64_t kKeepAnswered = 24 * 60 * 60;          // Seconds, one the member answered from stays this long when its name leads somewhere else
constexpr int64_t kMaxAhead = 60;                        // Seconds, the clock may go back by this
constexpr std::size_t kMaxAnswered = 4;                  // Addresses of one member that are remembered
constexpr std::size_t kMaxAddresses = 8;                 // Of one member in the file, ansekai-firewall takes no file that is too long
constexpr std::size_t kMarkSize = 16;                    // Letters of the hash of a key, enough to tell two of them apart

namespace
{
    namespace sockets = ansekai::network::sockets;

    struct Key
    {
        std::string id;
        std::string secret;
    };

    // Keys of members the admin forgot, every certificate that comes is looked up here
    std::mutex forgotten_mutex;
    std::set<std::string, std::less<>> forgotten;

    bool is_forgotten(std::string_view key)
    {
        std::scoped_lock lock(forgotten_mutex);

        return forgotten.contains(key);
    }

    void load_forgotten(Database &database)
    {
        std::set<std::string, std::less<>> keys;

        for (const auto &row : database.query("SELECT member_key FROM network_forgotten"))
        {
            keys.insert(*row[0]);
        }

        std::scoped_lock lock(forgotten_mutex);

        forgotten = std::move(keys);
    }

    // What a new server is given to join: the network, a secret that is good once, the key the main signs with and where the main is.
    // The key is the root of all trust of a member, it comes from the admin and not from the server that answers
    struct Invite
    {
        std::string network;
        std::string secret;
        std::string ticket_key;
        std::string main;
    };

    bool hex(std::string_view text, std::size_t size)
    {
        return text.size() == size && std::ranges::all_of(text, [](char letter) { return std::isdigit(static_cast<unsigned char>(letter)) || (letter >= 'a' && letter <= 'f'); });
    }

    std::optional<Key> parse_key(std::string_view text)
    {
        if (!text.starts_with(kKeyPrefix))
        {
            return std::nullopt;
        }

        text.remove_prefix(kKeyPrefix.size());

        std::size_t colon = text.find(':');

        if (colon == std::string_view::npos || !hex(text.substr(0, colon), kIdBytes * 2) || !hex(text.substr(colon + 1), kSecretBytes * 2))
        {
            return std::nullopt;
        }

        return Key{std::string(text.substr(0, colon)), std::string(text.substr(colon + 1))};
    }

    std::string invite_text(const Invite &invite)
    {
        return std::string(kInvitePrefix) + invite.network + ":" + invite.secret + ":" + invite.ticket_key + ":" + invite.main;
    }

    bool same(std::string_view left, std::string_view right)
    {
        return left.size() == right.size() && CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    void push_keys(Database &database);
    void new_keys(Database &database);
    void forget_key(Database &database, const std::string &name);
    void after_out(Database &database, const std::string &name, bool free);

    // The build of this server and the formats it reads, both sides of a join check that they share one
    json protocol_json()
    {
        return {{"software", ansekai::network::protocol::software()}, {"oldest", ansekai::network::protocol::kOldest}, {"newest", ansekai::network::protocol::kNewest}};
    }

    // A side that says nothing is from before formats had numbers and reads the first one
    bool shares_format(const json &body)
    {
        if (!body.is_object() || !body.contains("protocol") || !body["protocol"].is_object())
        {
            return ansekai::network::protocol::readable(1);
        }

        const json &protocol = body["protocol"];
        int oldest = protocol.contains("oldest") && protocol["oldest"].is_number_integer() ? protocol["oldest"].get<int>() : 1;
        int newest = protocol.contains("newest") && protocol["newest"].is_number_integer() ? protocol["newest"].get<int>() : 1;

        return ansekai::network::protocol::overlaps(oldest, newest);
    }

    Response no_shared_format()
    {
        return {.status = 426,
                .body = json{{"error", "protocol_unsupported"}, {"protocol", protocol_json()}}.dump()};
    }

    // A domain, or an address with its scheme and port when there is no domain yet: nothing before the host and nothing behind the port, scripts of the
    // servers build addresses from it
    bool valid_name(std::string_view name)
    {
        for (std::string_view scheme : {"https://", "http://"})
        {
            if (name.starts_with(scheme))
            {
                name.remove_prefix(scheme.size());
                break;
            }
        }

        // An IPv6 address stands in brackets, the port is what follows the last colon after them
        bool brackets = name.starts_with('[');
        std::size_t end = brackets ? name.find(']') : name.find(':');

        if (brackets && end == std::string_view::npos)
        {
            return false;
        }

        std::string_view host = brackets ? name.substr(1, end - 1) : name.substr(0, end);
        std::string_view port = end == std::string_view::npos ? "" : name.substr(brackets ? end + 1 : end);

        if (host.empty() || name.size() > kMaxName || (!port.empty() && (port.size() < 2 || port.size() > 6 || port.front() != ':')) ||
            !std::ranges::all_of(port.substr(std::min<std::size_t>(port.size(), 1)), [](char letter) { return letter >= '0' && letter <= '9'; }))
        {
            return false;
        }

        return brackets ? std::ranges::all_of(host, [](char letter) { return std::isxdigit(static_cast<unsigned char>(letter)) || letter == ':'; })
                        : std::isalnum(static_cast<unsigned char>(host.front())) &&
                              std::ranges::all_of(host, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '.' || letter == '-'; });
    }

    std::optional<Invite> parse_invite(std::string_view text)
    {
        if (!text.starts_with(kInvitePrefix))
        {
            return std::nullopt;
        }

        text.remove_prefix(kInvitePrefix.size());

        std::array<std::string_view, 3> parts;

        for (std::string_view &part : parts)
        {
            std::size_t colon = text.find(':');

            if (colon == std::string_view::npos)
            {
                return std::nullopt;
            }

            part = text.substr(0, colon);
            text.remove_prefix(colon + 1);
        }

        if (!hex(parts[0], kIdBytes * 2) || !hex(parts[1], kInviteBytes * 2) || !hex(parts[2], kTicketKeySize) || !valid_name(text))
        {
            return std::nullopt;
        }

        return Invite{std::string(parts[0]), std::string(parts[1]), std::string(parts[2]), std::string(text)};
    }

    std::string trim_name(std::string name)
    {
        while (!name.empty() && (name.back() == '/' || std::isspace(static_cast<unsigned char>(name.back()))))
        {
            name.pop_back();
        }

        std::size_t start = name.find_first_not_of(" \t");

        return start == std::string::npos ? "" : name.substr(start);
    }


    std::string own_name(const Config &config)
    {
        std::string name = trim_name(config.node_name.empty() ? config.public_url : config.node_name);

        return name.starts_with("https://") ? name.substr(8) : name;
    }

    json members_json(Database &database)
    {
        json members = json::array();

        for (const auto &row : database.query("SELECT name, role, to_char(joined_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), gossip_port, region, certificate "
                                              "FROM network_members ORDER BY role, joined_at, name"))
        {
            members.push_back({{"name", *row[0]},
                               {"role", *row[1]},
                               {"joinedAt", *row[2]},
                               {"gossipPort", std::stoi(*row[3])},
                               {"region", *row[4]},
                               {"certificate", ansekai::core::parse_json(*row[5])}});
        }

        return members;
    }

    uint16_t port_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_unsigned() && field->get<uint64_t>() <= 65535 ? static_cast<uint16_t>(field->get<uint64_t>()) : 0;
    }

    // Post JSON and get the status with the body, a status of 0 means that nothing answered
    std::pair<long, std::string> post_json(const std::string &url, const std::string &body)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string format = std::string(ansekai::network::protocol::kHeader) + ": " + std::to_string(ansekai::network::protocol::sending());
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(curl_slist_append(nullptr, "Content-Type: application/json"), format.c_str()),
                                                                            curl_slist_free_all);
        ansekai::http::Collected answer;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);

        long status = 0;

        if (curl_easy_perform(curl.get()) != CURLE_OK)
        {
            return {0, ""};
        }

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);

        return {status, std::move(answer.body)};
    }

    // Ask the main to admit this server. The code names the main and the key it signs with: an answer signed with another one is from somebody else
    std::expected<json, Response> join_main(const Invite &invite, const std::string &name, const std::string &region, uint16_t gossip_port, const ansekai::auth::SigningKeys &own,
                                            bool takes_games = true)
    {
        std::string request = json{{"network", invite.network}, {"invite", invite.secret}, {"name", name}, {"region", region}, {"gossipPort", gossip_port}, {"protocol", protocol_json()},
                                   {"memberKey", own.public_key}, {"takesGames", takes_games}}
                                  .dump();
        auto [status, text] = post_json(ansekai::network::url_of(invite.main) + "/api/network/join", request);
        json answer = ansekai::core::parse_json(text);

        if (status == 200 && answer.is_object() && text_field(answer, "network") == invite.network && answer.contains("members") && answer["members"].is_array() &&
            text_field(answer, "gossipKey").size() == kGossipKeyBytes * 2 && text_field(answer, "ticketKey") == invite.ticket_key && answer.contains("certificate") &&
            ansekai::network::certified(answer["certificate"], name, "node", region, invite.ticket_key) && ansekai::network::certificate_key(answer["certificate"]) == own.public_key &&
            text_field(answer, "memberSecret").size() == kMemberSecretBytes * 2)
        {
            return shares_format(answer) ? std::expected<json, Response>(answer) : std::unexpected(error_response(426, "protocol_unsupported"));
        }

        std::string error = answer.is_object() ? text_field(answer, "error") : "";

        std::cerr << "the main " << invite.main << " didn't admit this server, status " << status << (error.empty() ? "" : ": " + error) << std::endl;

        if (status == 403 || status == 409 || status == 426 || status == 400)
        {
            return std::unexpected(error_response(static_cast<int>(status), error.empty() ? "invalid_request" : error));
        }

        return std::unexpected(error_response(502, "main_unreachable"));
    }

    // The login of ScyllaDB the main hands out, an answer without one is from a main that has none or from before it did
    void take_scylla(Database &database, const json &answer)
    {
        if (!answer.contains("scylla") || !answer["scylla"].is_object())
        {
            return;
        }

        database.query("UPDATE site_settings SET scylla_user = $1, scylla_password = $2",
                       {text_field(answer["scylla"], "user"), ansekai::site::secrets::seal(text_field(answer["scylla"], "password"))});
    }

    // Keep the network and its members, the setup is done after this
    bool store_join(Database &database, const Invite &invite, const std::string &name, const std::string &region, const std::string &language, const json &answer,
                    const ansekai::auth::SigningKeys &own)
    {
        Transaction transaction(database);

        auto rows = database.query("UPDATE site_settings SET setup_done = true, role = 'node', language = $1, network_id = $2, network_secret = $3, node_name = $4, "
                                   "gossip_key = $5, region = $6, ticket_public = $7, certificate = $8, member_secret = $9, member_private = $10, member_public = $11 "
                                   "WHERE setup_done = false RETURNING id",
                                   {language, invite.network, ansekai::site::secrets::seal(text_field(answer, "networkSecret")), name, ansekai::site::secrets::seal(answer["gossipKey"].get<std::string>()), region, answer["ticketKey"].get<std::string>(),
                                    answer["certificate"].dump(), ansekai::site::secrets::seal(answer["memberSecret"].get<std::string>()), ansekai::site::secrets::seal(own.private_key), own.public_key});

        if (rows.empty())
        {
            return false;
        }

        for (const auto &member : answer["members"])
        {
            std::string member_name = member.is_object() ? text_field(member, "name") : "";
            std::string role = member.is_object() ? text_field(member, "role") : "";

            // Only members the main signed, a seed that lies about the list can't slip one in
            std::string member_region = member.is_object() ? text_field(member, "region") : "";
            const json certificate = member.is_object() && member.contains("certificate") ? member["certificate"] : json();

            if (valid_name(member_name) && (role == "main" || role == "node") &&
                ansekai::network::certified(certificate, member_name, role, member_region, answer["ticketKey"].get<std::string>()))
            {
                database.query("INSERT INTO network_members (name, role, gossip_port, region, certificate) VALUES ($1, $2, $3::int, $4, $5) "
                               "ON CONFLICT (name) DO UPDATE SET role = $2, gossip_port = $3::int, region = $4, certificate = $5",
                               {member_name, role, std::to_string(port_field(member, "gossipPort")), member_region, certificate.dump()});
            }
        }

        take_scylla(database, answer);
        transaction.commit();
        ansekai::site::load(database);
        ansekai::scylla::login_changed();

        return true;
    }

    std::string proof_of(const std::string &secret, const std::string &network, const std::string &name, int64_t time);
    int64_t now_seconds();

    json scylla_json(const ansekai::site::Settings &settings)
    {
        return {{"user", settings.scylla_user}, {"password", settings.scylla_password}};
    }

    // A public key of Ed25519 as hex, what a member proves it holds
    bool member_key_text(std::string_view text)
    {
        return hex(text, kTicketKeySize);
    }

    // The main admits a server that shows a code the admin made. The code is used up with the member it makes, a server that fails here can try again
    Response join(const Request &request, const Config &config)
    {
        auto settings = ansekai::site::settings();

        if (!settings->setup_done || settings->network_id.empty())
        {
            return error_response(404, "not_found");
        }

        // Only the main signs members, and a code goes straight to it: a node on the way could keep it for itself
        if (settings->role == "node")
        {
            return error_response(404, "not_the_main");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string name = trim_name(text_field(body, "name"));
        std::string invite = text_field(body, "invite");

        // A server from before the codes shows the key of the network, it opens nothing here anymore
        if (!hex(invite, kInviteBytes * 2) || text_field(body, "network") != settings->network_id)
        {
            return error_response(403, "wrong_join_code");
        }

        auto &database = ansekai::db::thread_connection();

        // Only who has a code that is still good hears more, like which names are taken. It is used up at the end, with the member it makes
        if (database.query("SELECT 1 FROM network_invites WHERE code_hash = $1 AND used_at IS NULL AND expires_at > now() AND (name = '' OR name = $2)", {ansekai::auth::sha256_hex(invite), name})
                .empty())
        {
            return error_response(403, "wrong_join_code");
        }

        if (!valid_name(name))
        {
            return error_response(400, "invalid_name");
        }

        if (!ansekai::network::allowed_address(name, config))
        {
            return error_response(400, "insecure_name");
        }

        // A node too old or too new for this build is told so, instead of joining and never understanding the others
        if (!shares_format(body))
        {
            return no_shared_format();
        }

        std::string region = text_field(body, "region").empty() ? kDefaultRegion : ansekai::network::clean_region(text_field(body, "region"));

        if (region.empty())
        {
            return error_response(400, "invalid_region");
        }

        // Who set the server up said whether new games open on it, one from before that question takes them
        if (body.contains("takesGames") && !body["takesGames"].is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        bool takes_games = body.value("takesGames", true);

        if (!database.query("SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
        {
            return error_response(409, "name_removed");
        }

        // Every member signs with a key of its own
        std::string member_key = text_field(body, "memberKey");

        if (!member_key_text(member_key))
        {
            return error_response(400, "invalid_member_key");
        }

        // The name of a member is its own, a server that comes back fresh under it is let in after the admin forgot the old one. One without a secret was never let in here:
        // it joined after the copy this main came back out of, and gossip brought its name
        if (!database.query("SELECT 1 FROM network_members WHERE name = $1 AND (role = 'main' OR secret <> '')", {name}).empty())
        {
            return error_response(409, "name_taken");
        }

        // The member proves who it is to the main with this secret later, like when the key of gossip changes
        std::string certificate = ansekai::network::certify(settings->ticket_private, name, "node", region, member_key);
        std::string secret = ansekai::auth::random_token(kMemberSecretBytes);
        uint16_t gossip_port = port_field(body, "gossipPort");

        {
            Transaction transaction(database);

            // One server for each code, two that come at once wait for each other here
            if (database.query("UPDATE network_invites SET used_at = now(), used_by = $2 WHERE code_hash = $1 AND used_at IS NULL AND expires_at > now() AND (name = '' OR name = $2) RETURNING 1",
                               {ansekai::auth::sha256_hex(invite), name})
                    .empty())
            {
                return error_response(403, "wrong_join_code");
            }

            // One that joins again takes no new games when the admin closed it for them before
            auto rows = database.query("INSERT INTO network_members (name, role, gossip_port, region, certificate, secret, member_key, signs_keys, takes_games) "
                                       "VALUES ($1, 'node', $2::int, $3, $4, $5, $6, true, $7) ON CONFLICT (name) DO UPDATE SET gossip_port = EXCLUDED.gossip_port, region = EXCLUDED.region, "
                                       "certificate = EXCLUDED.certificate, secret = EXCLUDED.secret, member_key = EXCLUDED.member_key, signs_keys = true, "
                                       "takes_games = network_members.takes_games AND EXCLUDED.takes_games WHERE network_members.role = 'node' AND network_members.secret = '' RETURNING takes_games",
                                       {name, std::to_string(gossip_port), region, certificate, ansekai::site::secrets::seal(secret), member_key, takes_games ? "true" : "false"});

            if (rows.empty())
            {
                return error_response(409, "name_taken");
            }

            takes_games = *rows.front()[0] == "t";
            transaction.commit();
        }

        ansekai::network::homes::load_members(database);
        ansekai::network::gossip::admit(name, "node", region, gossip_port, certificate);
        ansekai::site::alerts::tell("A server joined the network", name + " in " + region + ". If you made no code for it, take it out on the network page.");

        // The answer goes only to a server that showed a code, the key of gossip lets it talk to the others
        return {.body = json{{"network", settings->network_id},
                             {"gossipKey", settings->gossip_key},
                             {"ticketKey", settings->ticket_public},
                             {"certificate", json::parse(certificate)},
                             {"memberSecret", secret},
                             {"networkSecret", settings->network_secret},
                             {"scylla", scylla_json(*settings)},
                             {"takesGames", takes_games},
                             {"protocol", protocol_json()},
                             {"members", members_json(database)}}
                            .dump()};
    }

    // How the calls of this server went on each transport, the main shows its own
    json transports_json()
    {
        json all = json::object();

        for (auto transport : {ansekai::network::peers::Transport::Http, ansekai::network::peers::Transport::Tcp, ansekai::network::peers::Transport::Quic})
        {
            auto counts = ansekai::network::peers::counts(transport);

            all[std::string(ansekai::network::peers::name_of(transport))] = {{"calls", counts.calls}, {"fellBack", counts.fell_back}, {"averageUs", counts.average_us}};
        }

        return all;
    }

    // The members with what gossip says about them now, and the key that lets a new server in
    Response admin_network(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto settings = ansekai::site::settings();
        auto health = ansekai::network::gossip::health();
        json members = members_json(ansekai::db::thread_connection());

        // This server answers, so it is alive, then what gossip heard now, a member it hasn't heard of yet waits as unknown
        auto updating = ansekai::network::updating::state();

        health[settings->node_name] = {"alive", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(),
                                       ansekai::network::protocol::software(), ansekai::network::protocol::kOldest, ansekai::network::protocol::kNewest, 0,
                                       updating.active ? updating.deadline : 0, updating.rooms};

        std::map<std::string, std::pair<bool, int64_t>> games; // Does it take new games, and how many live there

        for (const auto &row : ansekai::db::thread_connection().query("SELECT m.name, m.takes_games, (SELECT count(*) FROM games g WHERE g.home = m.name AND g.deleted_at IS NULL) FROM network_members m"))
        {
            games[*row[0]] = {*row[1] == "t", std::stoll(*row[2])};
        }

        for (auto &member : members)
        {
            auto found = health.find(member["name"].get<std::string>());
            auto [takes, held] = games[member["name"].get<std::string>()];

            member["takesGames"] = takes;
            member["games"] = held;

            member["status"] = found != health.end() ? found->second.status : "unknown";
            member["lastSeen"] = found != health.end() ? found->second.last_seen : 0;
            member["software"] = found != health.end() ? found->second.software : "";
            member["protocol"] = found != health.end() && found->second.newest != 0 ? json::array({found->second.oldest, found->second.newest}) : json(nullptr);
            member["peerPort"] = found != health.end() && found->second.peer != 0 ? json(found->second.peer) : json(nullptr);
            // A member that updates takes no new rooms, its rooms end by the deadline and then it installs
            member["update"] = found != health.end() && found->second.update != 0 ? json{{"deadline", found->second.update}, {"rooms", found->second.rooms}} : json(nullptr);
            // Signs with a key of its own, a member from before member keys only has the key of gossip until it is updated
            member["signs"] = !ansekai::network::certificate_key(member["certificate"]).empty();
            member.erase("gossipPort");
            member.erase("certificate");
        }

        json invites = json::array();

        for (const auto &row : ansekai::db::thread_connection().query("SELECT code_hash, name, to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM network_invites "
                                                                      "WHERE used_at IS NULL AND expires_at > now() ORDER BY created_at"))
        {
            // The hash tells the codes apart, a code itself is only shown once
            invites.push_back({{"id", row[0]->substr(0, 16)}, {"name", *row[1]}, {"expiresAt", *row[2]}});
        }

        // The network speaks the newest format every member reads, an old member holds everyone back until it is updated
        return {.body = json{{"network", settings->network_id},
                             {"invites", invites},
                             {"name", settings->node_name},
                             {"region", settings->region},
                             {"format", ansekai::network::protocol::sending()},
                             {"newestFormat", ansekai::network::protocol::kNewest},
                             {"transport", settings->peer_transport},
                             {"transports", transports_json()},
                             {"members", members}}
                            .dump()};
    }

    // A code for one new server, shown once: only its hash stays here
    Response admin_invite(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string name = body.is_object() ? trim_name(text_field(body, "name")) : "";
        auto settings = ansekai::site::settings();

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (settings->role != "main" || settings->network_id.empty())
        {
            return error_response(409, "not_the_main");
        }

        if (!name.empty() && !valid_name(name))
        {
            return error_response(400, "invalid_name");
        }

        auto &database = ansekai::db::thread_connection();

        if (!name.empty() && !database.query("SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
        {
            return error_response(409, "name_removed");
        }

        // A server somebody was in comes back out of a copy: whoever has its keys is this server for everybody else. It joins again with the code, its games stay its own,
        // and what has the old keys is out from now on
        bool again = body.contains("again") && body["again"] == json(true);

        if (!name.empty() && !database.query("SELECT 1 FROM network_members WHERE name = $1 AND (role = 'main' OR (secret <> '' AND NOT $2))", {name, again ? "t" : "f"}).empty())
        {
            return error_response(409, "name_taken");
        }

        database.query("DELETE FROM network_invites WHERE expires_at < now() - interval '7 days'");

        if (std::stoi(*database.query("SELECT count(*) FROM network_invites WHERE used_at IS NULL AND expires_at > now()").front()[0]) >= kMaxInvites)
        {
            return error_response(409, "too_many_codes");
        }

        if (again && !database.query("SELECT 1 FROM network_members WHERE name = $1 AND secret <> ''", {name}).empty())
        {
            Transaction transaction(database);

            forget_key(database, name);
            database.query("UPDATE network_members SET secret = '', member_key = '', signs_keys = false WHERE name = $1", {name});
            new_keys(database);
            transaction.commit();
            after_out(database, name, true);
        }

        Invite invite{settings->network_id, ansekai::auth::random_token(kInviteBytes), settings->ticket_public, settings->node_name};
        auto rows = database.query("INSERT INTO network_invites (code_hash, name, expires_at) VALUES ($1, $2, now() + $3::interval) "
                                   "RETURNING to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
                                   {ansekai::auth::sha256_hex(invite.secret), name, std::string(kInviteLife)});

        return {.status = 201, .body = json{{"code", invite_text(invite)}, {"name", name}, {"expiresAt", *rows.front()[0]}}.dump()};
    }

    // A code that was given to the wrong hands opens nothing anymore
    Response admin_uninvite(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string id = body.is_object() ? text_field(body, "id") : "";

        if (!hex(id, 16) || ansekai::db::thread_connection().query("DELETE FROM network_invites WHERE left(code_hash, 16) = $1 AND used_at IS NULL RETURNING 1", {id}).empty())
        {
            return error_response(404, "code_not_found");
        }

        return {.body = "{}"};
    }

    // The games and accounts whose code rests on this server because it ended with them (core/crashes)
    json rests_here()
    {
        json rests = json::array();

        for (const auto &rest : ansekai::core::crashes::rests())
        {
            if (rests.size() < kMostRests)
            {
                rests.push_back({{"game", rest.game}, {"account", rest.account}, {"until", rest.until}});
            }
        }

        return rests;
    }

    // The same from the answer of a node, only what has the shape of it
    json rests_of(const json &state)
    {
        json rests = json::array();

        if (!state.contains("rests") || !state["rests"].is_array())
        {
            return rests;
        }

        for (const json &rest : state["rests"])
        {
            std::string game = rest.is_object() ? text_field(rest, "game") : "";
            std::string account = rest.is_object() ? text_field(rest, "account") : "";

            if (rests.size() < kMostRests && ansekai::core::is_uuid(game.empty() ? account : game) && (game.empty() || account.empty()) && rest.contains("until") &&
                rest["until"].is_number_integer())
            {
                rests.push_back({{"game", game}, {"account", account}, {"until", rest["until"]}});
            }
        }

        return rests;
    }

    // What the admin knows them by: the name of a game, the email of an account
    void name_rests(ansekai::db::Database &database, json &rests)
    {
        for (json &rest : rests)
        {
            std::string game = rest["game"];
            auto rows = game.empty() ? database.query("SELECT COALESCE(NULLIF(email, ''), username) FROM users WHERE id = $1", {rest["account"].get<std::string>()})
                                     : database.query("SELECT name FROM games WHERE id = $1", {game});

            rest["name"] = rows.empty() || !rows.front()[0] ? "" : *rows.front()[0];
        }
    }

    // The databases of one server: whether PostgreSQL and ScyllaDB answer it now, and whose code rests there
    json databases_here()
    {
        bool postgres = true;

        try
        {
            ansekai::db::thread_connection().query("SELECT 1");
        }
        catch (const ansekai::db::DatabaseError &)
        {
            postgres = false;
        }

        return {{"postgres", postgres},
                {"scylla", ansekai::scylla::enabled() ? json(ansekai::scylla::probe()) : json(nullptr)},
                {"scyllaProblem", ansekai::scylla::problem()},
                {"rests", rests_here()}};
    }

    // The main asks a node for its databases, the network page shows them
    Response node_databases(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);

        if (ansekai::site::settings()->role != "node" || !ticket || ticket->user != "-" || ticket->game != "-")
        {
            return error_response(404, "not_found");
        }

        return {.body = databases_here().dump()};
    }

    // Which databases every server reaches. The nodes are asked at the same time, one that doesn't answer is null
    Response admin_databases(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto settings = ansekai::site::settings();
        json members = json::object();
        std::vector<std::pair<std::string, std::future<json>>> asked;

        for (const auto &row : ansekai::db::thread_connection().query("SELECT name FROM network_members WHERE role = 'node'"))
        {
            asked.emplace_back(*row[0], std::async(std::launch::async, [name = *row[0], ticket = ansekai::network::homes::ticket("-", "-", *row[0], std::chrono::seconds(60))]() -> json
            {
                auto answer = ansekai::network::homes::call_member(name, "GET", "/api/network/databases", "", "", ticket);
                json state = answer && answer->status == 200 ? ansekai::core::parse_json(answer->body) : json(nullptr);

                if (!state.is_object())
                {
                    return nullptr;
                }

                auto flag = [&state](const char *field) { return state.contains(field) && state[field].is_boolean() ? state[field] : json(nullptr); };

                return {{"postgres", flag("postgres")}, {"scylla", flag("scylla")}, {"scyllaProblem", ansekai::core::start_of(text_field(state, "scyllaProblem"), 200)}, {"rests", rests_of(state)}};
            }));
        }

        members[settings->node_name] = databases_here();

        for (auto &[name, answer] : asked)
        {
            members[name] = answer.get();
        }

        for (json &state : members)
        {
            if (state.is_object())
            {
                name_rests(ansekai::db::thread_connection(), state["rests"]);
            }
        }

        return {.body = json{{"members", members}, {"scylla", {{"configured", ansekai::scylla::enabled()}, {"user", settings->scylla_user}, {"passwordSet", !settings->scylla_password.empty()}}}}.dump()};
    }

    // Whose code runs again on this server
    Response lift_here(const json &body)
    {
        if (!body.is_object() || !ansekai::core::crashes::lift(text_field(body, "game"), text_field(body, "account")))
        {
            return error_response(404, "rest_not_found");
        }

        return {.body = "{}"};
    }

    // The admin found that a game or an account isn't to blame for the end of a server
    Response admin_lift(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string member = body.is_object() ? text_field(body, "member") : "";

        if (!ansekai::auth::is_json(request) || member.empty())
        {
            return error_response(400, "invalid_request");
        }

        if (member == ansekai::site::settings()->node_name)
        {
            return lift_here(body);
        }

        if (ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE role = 'node' AND name = $1", {member}).empty())
        {
            return error_response(404, "member_not_found");
        }

        auto answer = ansekai::network::homes::call_member(member, "POST", "/api/network/lift", json{{"game", text_field(body, "game")}, {"account", text_field(body, "account")}}.dump(),
                                                           "application/json", ansekai::network::homes::member_ticket("lift", "-", "-", member, std::chrono::seconds(60)));

        if (!answer)
        {
            return answer.error();
        }

        return answer->status == 200 ? Response{.body = "{}"} : error_response(answer->status == 404 ? 404 : 502, answer->status == 404 ? "rest_not_found" : "node_failed");
    }

    // The main passes it on to the server where the code rests
    Response node_lift(const Request &request)
    {
        if (ansekai::site::settings()->role != "node" || !ansekai::network::homes::read_member_ticket(request, "lift"))
        {
            return error_response(404, "not_found");
        }

        return lift_here(ansekai::core::parse_json(request.body));
    }

    // The login of ScyllaDB: kept locked here, used at once and handed to every node
    Response admin_scylla(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string user = body.is_object() ? text_field(body, "user") : "";
        std::string password = body.is_object() ? text_field(body, "password") : "";

        if (!ansekai::auth::is_json(request) || !body.is_object() || user.size() > kMaxLogin || password.size() > kMaxLogin || (user.empty() && !password.empty()))
        {
            return error_response(400, "invalid_login");
        }

        auto &database = ansekai::db::thread_connection();

        // Without a password the one there stays, only the name changes; an empty name takes both away
        if (user.empty() || !password.empty())
        {
            database.query("UPDATE site_settings SET scylla_user = $1, scylla_password = $2", {user, ansekai::site::secrets::seal(password)});
        }
        else
        {
            database.query("UPDATE site_settings SET scylla_user = $1", {user});
        }

        ansekai::site::load(database);
        ansekai::scylla::login_changed();
        push_keys(database);

        return {.body = "{}"};
    }

    // The main picks how members call each other, the nodes learn it the next time they ask for the key of gossip
    Response admin_transport(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string transport = body.is_object() ? text_field(body, "transport") : "";

        if (!ansekai::auth::is_json(request) || !ansekai::network::peers::transport_from(transport))
        {
            return error_response(400, "invalid_transport");
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE site_settings SET peer_transport = $1", {transport});
        ansekai::site::load(database);

        return {.body = json{{"transport", transport}}.dump()};
    }

    // New games open on this server, or go to the other ones of its region from now on. What lives there stays either way
    Response admin_games(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string name = body.is_object() ? text_field(body, "name") : "";

        if (!ansekai::auth::is_json(request) || name.empty() || !body.contains("takes") || !body["takes"].is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        // Only the main picks the server of a game
        if (ansekai::site::settings()->role != "main")
        {
            return error_response(409, "not_the_main");
        }

        bool takes = body["takes"].get<bool>();

        // It waits for the games that are written there at this moment, after the answer none comes anymore
        if (ansekai::db::thread_connection().query("UPDATE network_members SET takes_games = $1 WHERE name = $2 RETURNING 1", {takes ? "true" : "false", name}).empty())
        {
            return error_response(404, "member_not_found");
        }

        return {.body = json{{"name", name}, {"takesGames", takes}}.dump()};
    }

    // What the setup asked, but the admin account: the language, who opens the site, the landing page, the region and the name
    // A new region only renames the region of this server and of its games, nothing moves
    Response admin_setup(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("public") || !body["public"].is_boolean() || !body.contains("landing") ||
            !body["landing"].is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        std::string language = text_field(body, "language");
        std::string region = ansekai::network::clean_region(text_field(body, "region"));
        std::string name = trim_name(text_field(body, "name"));

        if (language != "en" && language != "tr")
        {
            return error_response(400, "invalid_request");
        }

        if (region.empty())
        {
            return error_response(400, "invalid_region");
        }

        if (!valid_name(name))
        {
            return error_response(400, "invalid_name");
        }

        auto settings = ansekai::site::settings();
        auto &database = ansekai::db::thread_connection();
        Transaction transaction(database);

        if (name != settings->node_name)
        {
            if (!database.query("SELECT 1 FROM network_members WHERE name <> $1 LIMIT 1", {settings->node_name}).empty())
            {
                return error_response(409, "name_locked");
            }

            // What it used in the open months goes with it, under another name all of it would look new
            ansekai::billing::counted::rename(database, settings->node_name, name);
            database.query("UPDATE network_members SET name = $1 WHERE name = $2", {name, settings->node_name});
            database.query("UPDATE games SET home = $1 WHERE home = $2 OR home = ''", {name, settings->node_name});
        }

        database.query("UPDATE site_settings SET language = $1, public = $2, landing = $3, region = $4, node_name = $5",
                       {language, body["public"].get<bool>() ? "true" : "false", body["landing"].get<bool>() ? "true" : "false", region, name});
        database.query("UPDATE network_members SET region = $1 WHERE name = $2", {region, name});
        database.query("UPDATE games SET region = $1 WHERE home = $2", {region, name});
        transaction.commit();
        ansekai::site::load(database);

        // A new name or region needs a new certificate, gossip carries it with the news
        ansekai::network::certify_members(database);

        return {.body = "{}"};
    }

    // What a member signs when it asks the main for the keys
    std::string keys_text(const std::string &network, const std::string &name, int64_t time)
    {
        return "network-keys\n" + network + "\n" + name + "\n" + std::to_string(time);
    }

    // What the main signs with the key of its paper in the answer
    std::string answer_text(const std::string &name, int64_t time, const std::string &gossip_key, const std::string &network_secret)
    {
        return "network-keys\n" + name + "\n" + std::to_string(time) + "\n" + gossip_key + "\n" + network_secret;
    }

    std::string proof_of(const std::string &secret, const std::string &network, const std::string &name, int64_t time)
    {
        std::string text = network + "\n" + name + "\n" + std::to_string(time);
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned int size = 0;
        static constexpr char kHex[] = "0123456789abcdef";
        std::string hex;

        HMAC(EVP_sha256(), secret.data(), static_cast<int>(secret.size()), reinterpret_cast<const unsigned char *>(text.data()), text.size(), out, &size);

        for (unsigned int index = 0; index < size; index++)
        {
            hex += kHex[out[index] >> 4];
            hex += kHex[out[index] & 15];
        }

        return hex;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // What members that were forgotten signed with, by their name
    json forgotten_keys(Database &database)
    {
        json keys = json::array();

        for (const auto &row : database.query("SELECT name, member_key FROM network_forgotten ORDER BY forgotten_at"))
        {
            keys.push_back({{"name", *row[0]}, {"key", *row[1]}});
        }

        return keys;
    }

    json removed_names(Database &database)
    {
        json names = json::array();

        for (const auto &row : database.query("SELECT name FROM network_removed ORDER BY removed_at"))
        {
            names.push_back(*row[0]);
        }

        return names;
    }

    // A member is out for good, what it signed its use with stays: its months are still on the bill
    void take_out(Database &database, const std::string &name)
    {
        std::string key;

        for (const auto &row : database.query("SELECT certificate FROM network_members WHERE name = $1", {name}))
        {
            key = ansekai::network::certificate_key(ansekai::core::parse_json(*row[0]));
        }

        database.query("INSERT INTO network_removed (name, member_key) VALUES ($1, $2) ON CONFLICT DO NOTHING", {name, key});
        database.query("DELETE FROM network_members WHERE name = $1", {name});
    }

    // A new key of gossip, the key of the network and the names that are out, from the main, on a node
    // A node keeps the key of the network for its releases, it asks for them with it; empty is a main from before it told it
    void take_key(Database &database, const std::string &gossip_key, const std::string &network_secret, const json &removed, const json &forgotten)
    {
        Transaction transaction(database);

        database.query("UPDATE site_settings SET gossip_key = $1", {ansekai::site::secrets::seal(gossip_key)});

        if (network_secret.size() == kSecretBytes * 2)
        {
            database.query("UPDATE site_settings SET network_secret = $1", {ansekai::site::secrets::seal(network_secret)});
        }

        for (const auto &name : removed)
        {
            if (name.is_string())
            {
                take_out(database, name.get<std::string>());
                ansekai::network::gossip::forget(name.get<std::string>());
                ansekai::network::peers::drop(name.get<std::string>());
            }
        }

        // The old key of a name that is free again opens nothing here either, a new server under the name has another one
        std::vector<std::string> dropped;

        for (const auto &member : forgotten)
        {
            std::string name = member.is_object() ? text_field(member, "name") : "";
            std::string key = member.is_object() ? text_field(member, "key") : "";

            if (member_key_text(key) && !database.query("INSERT INTO network_forgotten (member_key, name) VALUES ($1, $2) ON CONFLICT DO NOTHING RETURNING 1", {key, name}).empty())
            {
                for (const auto &row : database.query("SELECT certificate FROM network_members WHERE name = $1", {name}))
                {
                    if (ansekai::network::certificate_key(ansekai::core::parse_json(*row[0])) == key)
                    {
                        database.query("DELETE FROM network_members WHERE name = $1", {name});
                        dropped.push_back(name);
                    }
                }
            }
        }

        transaction.commit();
        load_forgotten(database);
        ansekai::site::load(database);

        // Only now: before their keys count as forgotten the news of another server would bring them back
        for (const std::string &name : dropped)
        {
            ansekai::network::gossip::drop(name);
            ansekai::network::peers::drop(name);
        }
    }

    // The main tells a node about a new key at once, a node that was away asks for it itself
    Response node_rekey(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        json body = ansekai::core::parse_json(request.body);

        if (ansekai::site::settings()->role != "node" || !ticket || ticket->user != "-" || ticket->game != "-")
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || text_field(body, "gossipKey").size() != kGossipKeyBytes * 2 || !body.contains("removed") || !body["removed"].is_array())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();

        take_scylla(database, body);
        take_key(database, text_field(body, "gossipKey"), text_field(body, "networkSecret"), body["removed"], body.contains("forgotten") ? body["forgotten"] : json::array());
        ansekai::scylla::login_changed();

        return {.body = "{}"};
    }

    // The main moves the deadline of the update of this node, the admin asked for it
    Response node_update(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        json body = ansekai::core::parse_json(request.body);

        if (ansekai::site::settings()->role != "node" || !ticket || ticket->user != "-" || ticket->game != "-")
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || !body.contains("deadline") || !body["deadline"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        if (!ansekai::network::updating::set_deadline(body["deadline"].get<int64_t>()))
        {
            return error_response(409, "not_updating");
        }

        return {.body = "{}"};
    }

    // A member asks the main for the key of gossip, it proves who it is with the secret it got when it joined
    Response key_for_member(const Request &request)
    {
        auto settings = ansekai::site::settings();
        json body = ansekai::core::parse_json(request.body);

        if (settings->role != "main" || settings->network_id.empty())
        {
            return error_response(404, "not_found");
        }

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("time") || !body["time"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        std::string name = text_field(body, "name");
        int64_t time = body["time"].get<int64_t>();
        auto &database = ansekai::db::thread_connection();

        if (!database.query("SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
        {
            return error_response(403, "removed");
        }

        auto rows = database.query("SELECT secret, role, region, member_key, certificate, signs_keys FROM network_members WHERE name = $1 AND secret <> ''", {name});

        if (rows.empty() || std::abs(time - now_seconds()) > kMaxProofAge || !same(text_field(body, "proof"), proof_of(ansekai::site::secrets::open(*rows.front()[0]), settings->network_id, name, time)))
        {
            return error_response(403, "wrong_proof");
        }

        // A node that knows a newer main shows its paper here as well: this one ends with it, and its keys help nobody anymore
        if (body.contains("office"))
        {
            ansekai::office::papers::hear(body["office"]);

            if (ansekai::office::papers::is_closed())
            {
                return error_response(503, "office");
            }
        }

        // The secret went through other hands when a member joined through a seed, the key it signs with never left it: a member that signed this question
        // once always has to. One on a build from before that doesn't sign it yet
        bool signs = !rows.front()[3]->empty() && ansekai::auth::verify_signature(*rows.front()[3], keys_text(settings->network_id, name, time), text_field(body, "signature"));

        if (!signs && *rows.front()[5] == "t")
        {
            return error_response(403, "wrong_proof");
        }

        if (signs && *rows.front()[5] != "t")
        {
            database.query("UPDATE network_members SET signs_keys = true WHERE name = $1", {name});
        }

        // A member from before member keys makes its pair after the update and tells it here, the secret proves it is that member.
        // Gossip takes the key from the member itself, once it signs with the certificate it gets here: the others never wait for signatures of a
        // member that doesn't make them yet. A key that is there only changes with a signature of it: the secret went through the seed the member
        // joined with, the private key never left the member
        std::string member_key = text_field(body, "memberKey");
        std::string certificate = *rows.front()[4];
        const std::string &kept_key = *rows.front()[3];

        if (member_key_text(member_key) && member_key != kept_key && !kept_key.empty() &&
            !ansekai::auth::verify_signature(kept_key, "member-key\n" + settings->network_id + "\n" + name + "\n" + std::to_string(time) + "\n" + member_key,
                                             text_field(body, "keySignature")))
        {
            return error_response(403, "key_signature");
        }

        if (member_key_text(member_key) && member_key != kept_key)
        {
            certificate = ansekai::network::certify(settings->ticket_private, name, *rows.front()[1], *rows.front()[2], member_key, ansekai::core::parse_json(certificate));
            database.query("UPDATE network_members SET member_key = $1, certificate = $2 WHERE name = $3", {member_key, certificate, name});
        }

        return {.body = json{{"gossipKey", settings->gossip_key},
                             {"networkSecret", settings->network_secret},
                             {"office", ansekai::office::papers::proof_of(answer_text(name, time, settings->gossip_key, settings->network_secret))},
                             {"removed", removed_names(database)},
                             {"forgotten", forgotten_keys(database)},
                             {"scylla", scylla_json(*settings)},
                             {"peerTransport", settings->peer_transport},
                             {"certificate", ansekai::core::parse_json(certificate)}}
                            .dump()};
    }

    json keys_json(Database &database)
    {
        auto settings = ansekai::site::settings();

        return {{"gossipKey", settings->gossip_key}, {"networkSecret", settings->network_secret}, {"removed", removed_names(database)}, {"forgotten", forgotten_keys(database)},
                {"scylla", scylla_json(*settings)}};
    }

    void new_keys(Database &database)
    {
        database.query("UPDATE site_settings SET gossip_key = $1, network_secret = $2", {ansekai::site::secrets::seal(ansekai::auth::random_token(kGossipKeyBytes)), ansekai::site::secrets::seal(ansekai::auth::random_token(kSecretBytes))});
    }

    // What a member signs with opens nothing any more. The keys every member shares come after its row changed, like everywhere else: who waits for that row mustn't
    // hold the settings of the server
    void forget_key(Database &database, const std::string &name)
    {
        database.query("INSERT INTO network_forgotten (member_key, name) SELECT member_key, name FROM network_members WHERE name = $1 AND member_key <> '' ON CONFLICT DO NOTHING", {name});
    }

    // Once a member is out in the database this server and the others let go of it. Is its name free for another one
    void after_out(Database &database, const std::string &name, bool free)
    {
        load_forgotten(database);
        ansekai::site::load(database);
        ansekai::network::homes::load_members(database);
        free ? ansekai::network::gossip::drop(name) : ansekai::network::gossip::forget(name);
        ansekai::network::peers::drop(name);
        ansekai::office::papers::forget(database, name);
        push_keys(database);
    }

    // Every node this main let in gets the keys now, a node that doesn't answer asks for them itself within a minute. A name only gossip knows gets none
    void push_keys(Database &database)
    {
        for (const auto &row : database.query("SELECT name FROM network_members WHERE role = 'node' AND secret <> ''"))
        {
            ansekai::network::push_keys_to(database, *row[0]);
        }
    }

    // The admin takes a member out: its name is never admitted again and everyone else gets a new key of gossip
    // The admin ends the update of a server sooner: its rooms close at the new deadline, now ends them at once
    Response admin_update(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string name = body.is_object() ? text_field(body, "name") : "";

        if (name.empty() || !body.contains("deadline") || !body["deadline"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        int64_t deadline = body["deadline"].get<int64_t>();

        if (name == ansekai::site::settings()->node_name)
        {
            return ansekai::network::updating::set_deadline(deadline) ? Response{.body = "{}"} : error_response(409, "not_updating");
        }

        if (ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE name = $1", {name}).empty())
        {
            return error_response(404, "member_not_found");
        }

        auto answer = ansekai::network::homes::call_member(name, "POST", "/api/network/update", json{{"deadline", deadline}}.dump(), "application/json",
                                                           ansekai::network::homes::ticket("-", "-", name, std::chrono::seconds(60)));

        if (!answer)
        {
            return error_response(502, "member_unreachable");
        }

        return answer->status == 200 ? Response{.body = "{}"} : error_response(answer->status == 409 ? 409 : 502, answer->status == 409 ? "not_updating" : "member_failed");
    }

    Response admin_remove(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string name = body.is_object() ? text_field(body, "name") : "";
        auto settings = ansekai::site::settings();
        auto &database = ansekai::db::thread_connection();

        if (name.empty() || name == settings->node_name)
        {
            return error_response(400, "invalid_name");
        }

        if (database.query("SELECT 1 FROM network_members WHERE name = $1", {name}).empty())
        {
            return error_response(404, "member_not_found");
        }

        // The member knew both keys: a new key of gossip keeps it out of gossip and a new key of the network keeps it from joining under another name
        // Forget leaves the name free, for a server whose disk is gone and that comes back fresh under the same name; its old secret and key are no use then
        bool forget = body.is_object() && body.contains("forget") && body["forget"].is_boolean() && body["forget"].get<bool>();

        // A fresh server under the name would hold its games with nothing of theirs; they go first, or the name stays taken
        if (forget)
        {
            auto held = std::stoll(*database.query("SELECT count(*) FROM games WHERE home = $1 AND deleted_at IS NULL", {name}).front()[0]);

            if (held > 0)
            {
                return {.status = 409, .body = json{{"error", "member_has_games"}, {"games", held}}.dump()};
            }
        }

        {
            Transaction transaction(database);

            if (forget)
            {
                forget_key(database, name);
                database.query("DELETE FROM network_members WHERE name = $1", {name});
            }
            else
            {
                take_out(database, name);
            }

            new_keys(database);
            transaction.commit();
        }

        after_out(database, name, forget);

        auto games = database.query("SELECT count(*) FROM games WHERE home = $1", {name});

        return {.body = json{{"removed", name}, {"games", std::stoll(*games.front()[0])}}.dump()};
    }

    // The keys every member shares are made new, like after the main or a node was broken into: the one of gossip and the one releases are asked with
    Response admin_renew(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();

        if (ansekai::site::settings()->role != "main")
        {
            return error_response(409, "not_the_main");
        }

        new_keys(database);
        ansekai::site::load(database);
        push_keys(database);

        return {.body = "{}"};
    }
} // namespace

/**
 * The address of a member
 */
std::string ansekai::network::url_of(const std::string &name)
{
    // A bare name is a domain behind TLS, a test or a machine without a domain writes the whole address
    return name.contains("://") ? name : "https://" + name;
}

namespace
{
    std::filesystem::path members_file;

    // The addresses each member was seen at and when, only the jobs of the network use it
    std::map<std::string, std::map<std::string, std::chrono::steady_clock::time_point>> addresses_seen;

    // The host in the name of a member
    std::string host_of(std::string_view name)
    {
        if (std::size_t scheme = name.find("://"); scheme != std::string_view::npos)
        {
            name.remove_prefix(scheme + 3);
        }

        name = name.substr(0, name.find('/'));

        return std::string(name.starts_with('[') ? name.substr(1, name.find(']') - 1) : name.substr(0, name.find(':')));
    }

    std::vector<std::string> lines_of(const std::string &text)
    {
        std::istringstream stream(text);
        std::vector<std::string> lines;

        for (std::string line; std::getline(stream, line);)
        {
            if (!line.empty() && !line.starts_with('#'))
            {
                lines.push_back(line);
            }
        }

        return lines;
    }
} // namespace

/**
 * Configure
 */
void ansekai::network::configure(const core::Config &config)
{
    members_file = config.members_path;
}

/**
 * An ip as the firewall takes it
 */
std::string ansekai::network::plain_ip(const std::string &ip)
{
    constexpr std::string_view kMapped = "::ffff:";

    return ip.starts_with(kMapped) && ip.contains('.') ? ip.substr(kMapped.size()) : ip;
}

/**
 * Drop the addresses that are too old, and all but the last few
 */
void ansekai::network::trim_answered(Answered &answered, int64_t now)
{
    // One from a clock that was ahead would stay for as long as that clock was
    std::erase_if(answered, [now](const auto &entry) { return now - entry.second > kKeepAnswered || entry.second > now + kMaxAhead; });

    while (answered.size() > kMaxAnswered)
    {
        answered.erase(std::ranges::min_element(answered, {}, &Answered::value_type::second));
    }
}

/**
 * The addresses a member answered from as text
 */
std::string ansekai::network::answered_text(const Answered &answered, const std::string &gossip_key)
{
    return json{{"key", ansekai::auth::sha256_hex(gossip_key).substr(0, kMarkSize)}, {"at", answered}}.dump();
}

/**
 * And back
 */
ansekai::network::Answered ansekai::network::answered_from(const std::string &text, const std::string &gossip_key, int64_t now)
{
    json kept = ansekai::core::parse_json(text);
    Answered answered;

    if (!kept.is_object() || text_field(kept, "key") != ansekai::auth::sha256_hex(gossip_key).substr(0, kMarkSize) || !kept.contains("at") || !kept["at"].is_object())
    {
        return answered;
    }

    for (const auto &[ip, at] : kept["at"].items())
    {
        in6_addr parsed;

        // Lines of a file for root, nothing but an ip gets there
        if (at.is_number_integer() && (inet_pton(AF_INET, ip.c_str(), &parsed) == 1 || inet_pton(AF_INET6, ip.c_str(), &parsed) == 1))
        {
            answered[ip] = at.get<int64_t>();
        }
    }

    trim_answered(answered, now);

    return answered;
}

/**
 * The addresses a member answers from although its name leads somewhere else
 */
std::set<std::string> ansekai::network::answering_elsewhere(const Answered &answered, const std::optional<std::vector<std::string>> &found)
{
    // Only the place it is at is written down again and again, so the last answer says where that is. While its name leads there any other address is
    // one it left, or one somebody passes its packets through
    if (found && !answered.empty())
    {
        int64_t last = std::ranges::max(answered | std::views::values);

        if (std::ranges::all_of(answered, [&found, last](const auto &entry) { return entry.second < last || std::ranges::contains(*found, entry.first); }))
        {
            return {};
        }
    }

    auto names = answered | std::views::keys;

    return {names.begin(), names.end()};
}

/**
 * The addresses of a member that stay open
 */
std::set<std::string> ansekai::network::open_addresses(std::map<std::string, std::chrono::steady_clock::time_point> &seen, const std::optional<std::vector<std::string>> &found,
                                                       const std::vector<std::string> &listed, std::chrono::steady_clock::time_point now)
{
    // Without an answer the addresses of the last one stay, the member didn't go anywhere because a name server did.
    // As long as it has none, one of the listed ones may be its own and none of them goes
    if (!found && seen.empty())
    {
        return {listed.begin(), listed.end()};
    }

    if (found)
    {
        for (const std::string &address : *found)
        {
            seen[address] = now;
        }

        std::erase_if(seen, [now](const auto &entry) { return now - entry.second > kKeepAddress; });

        // A name that leads somewhere else every minute fills no file
        while (seen.size() > kMaxAddresses)
        {
            seen.erase(std::ranges::min_element(seen, {}, [](const auto &entry) { return entry.second; }));
        }
    }

    auto names = seen | std::views::keys;

    return {names.begin(), names.end()};
}

/**
 * Write the addresses of the other members
 */
void ansekai::network::write_members(Database &database)
{
    auto settings = ansekai::site::settings();

    if (members_file.empty() || settings->network_id.empty())
    {
        return;
    }

    std::string before;

    if (std::ifstream current(members_file); current)
    {
        before.assign((std::istreambuf_iterator<char>(current)), std::istreambuf_iterator<char>());
    }

    // Every address a member name points to, v4 and v6: the firewall must know the one the member calls from. All names are asked at once
    std::vector<std::pair<std::string, std::future<sockets::Found>>> asked;
    std::map<std::string, Answered> heard_at; // Where each of them answered in the last day
    int64_t now = now_seconds();

    for (const auto &row : database.query("SELECT name, addresses::text FROM network_members WHERE name <> $1", {settings->node_name}))
    {
        asked.emplace_back(*row[0], sockets::lookup(host_of(*row[0]), 0, SOCK_DGRAM));
        heard_at[*row[0]] = answered_from(*row[1], settings->gossip_key, now);
    }

    std::erase_if(addresses_seen, [&asked](const auto &entry) { return std::ranges::none_of(asked, [&entry](const auto &item) { return item.first == entry.first; }); });

    auto until = std::chrono::steady_clock::now() + kLookupTimeout;
    std::set<std::string> addresses;

    for (auto &[name, answer] : asked)
    {
        auto answered = answer.wait_until(until) == std::future_status::ready ? answer.get() : std::nullopt;
        std::optional<std::vector<std::string>> found;

        for (const sockets::Address &address : answered ? *answered : std::vector<sockets::Address>())
        {
            char text[NI_MAXHOST];

            if (found && found->size() >= kMaxAddresses)
            {
                break;
            }

            if (getnameinfo(reinterpret_cast<const sockaddr *>(&address.value), address.size, text, sizeof(text), nullptr, 0, NI_NUMERICHOST) == 0)
            {
                found = found ? std::move(found) : std::vector<std::string>();
                found->push_back(plain_ip(text));
            }
        }

        // The name exists without an address, that is an answer too
        if (answered && !found)
        {
            found.emplace();
        }

        // The file of before says nothing about whose address is whose, it only helps out for a member nothing is known of
        const Answered &known = heard_at[name];

        addresses.merge(open_addresses(addresses_seen[name], found, known.empty() ? lines_of(before) : std::vector<std::string>(), std::chrono::steady_clock::now()));
        addresses.merge(answering_elsewhere(known, found));
    }

    std::string text = "# The addresses of the other members of the network, the server writes them and ansekai-firewall opens its ports to them\n";

    for (const std::string &address : addresses)
    {
        text += address + "\n";
    }

    // Most minutes nothing changed, the file and its time stay
    if (before == text)
    {
        return;
    }

    // A file is replaced in one rename, root never reads half of it
    std::filesystem::path part = members_file.string() + ".part";
    std::error_code error;

    {
        std::ofstream file(part, std::ios::trunc);
        file << text;

        if (!file)
        {
            return;
        }
    }

    std::filesystem::rename(part, members_file, error);
}

/**
 * A region as people write it, empty means that it can't be one
 */
std::string ansekai::network::clean_region(const std::string &text)
{
    std::string region = trim_name(text);
    bool valid = !region.empty() && region.size() <= kMaxRegion &&
                 std::ranges::all_of(region, [](char letter)
                 {
                     auto byte = static_cast<unsigned char>(letter);

                     // Bytes above 127 are letters of UTF-8 like ü or ş
                     return byte >= 128 || std::isalnum(byte) || std::string_view(" -_.()").contains(letter);
                 });

    return valid ? region : "";
}

/**
 * A certificate of the main for a member
 */
std::string ansekai::network::certify(const std::string &private_key, const std::string &name, const std::string &role, const std::string &region, const std::string &key,
                                      const json &before)
{
    int64_t issued = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    // Members take a certificate over the one they know only when it was signed later, a clock that was ahead for a while and went back changes nothing about that
    if (before.is_object() && before.contains("issued") && before["issued"].is_number_integer())
    {
        issued = std::max(issued, before["issued"].get<int64_t>() + 1);
    }

    std::string text = std::string(kCertificatePrefix) + "\n" + name + "\n" + role + "\n" + region + "\n" + std::to_string(issued);
    json certificate = {{"name", name}, {"role", role}, {"region", region}, {"issued", issued}, {"signature", ansekai::auth::sign(private_key, text)}};

    // A build from before member keys checks the first signature and passes the key by, the second one ties the key to the same member
    if (!key.empty())
    {
        certificate["key"] = key;
        certificate["keySignature"] = ansekai::auth::sign(private_key, text + "\n" + key);
    }

    return certificate.dump();
}

/**
 * The key a certificate carries
 */
std::string ansekai::network::certificate_key(const json &certificate)
{
    return certificate.is_object() && certificate.contains("key") && certificate["key"].is_string() ? certificate["key"].get<std::string>() : "";
}

/**
 * Is it a certificate of the main for exactly this member
 */
bool ansekai::network::certified(const json &certificate, const std::string &name, const std::string &role, const std::string &region, const std::string &public_key)
{
    // It may come from any member: a field of another type makes it no certificate, never an error that ends the thread
    if (!certificate.is_object() || text_field(certificate, "name") != name || text_field(certificate, "role") != role || text_field(certificate, "region") != region ||
        !certificate.contains("issued") || !certificate["issued"].is_number_integer() || public_key.empty())
    {
        return false;
    }

    std::string text = std::string(kCertificatePrefix) + "\n" + name + "\n" + role + "\n" + region + "\n" + std::to_string(certificate["issued"].get<int64_t>());

    if (!ansekai::auth::verify_signature(public_key, text, text_field(certificate, "signature")))
    {
        return false;
    }

    // A key nobody signed makes the certificate no certificate, not one without a key
    if (certificate.contains("key"))
    {
        std::string key = certificate_key(certificate);

        // The admin forgot the member that had this key, its name is of a new server or of nobody
        if (is_forgotten(key))
        {
            return false;
        }

        return member_key_text(key) && certificate.contains("keySignature") && certificate["keySignature"].is_string() &&
               ansekai::auth::verify_signature(public_key, text + "\n" + key, certificate["keySignature"].get<std::string>());
    }

    return true;
}

/**
 * The key a member signs with
 */
std::string ansekai::network::member_key(const std::string &name)
{
    auto health = ansekai::network::gossip::health();

    if (auto found = health.find(name); found != health.end())
    {
        return found->second.key;
    }

    // Gossip hasn't started yet or doesn't know it, the database has what it heard before
    auto rows = ansekai::db::thread_connection().query("SELECT certificate FROM network_members WHERE name = $1", {name});

    return rows.empty() ? "" : certificate_key(ansekai::core::parse_json(*rows.front()[0]));
}

/**
 * Is the name one of the network
 */
bool ansekai::network::known_member(const std::string &name)
{
    if (ansekai::network::gossip::health().contains(name))
    {
        return true;
    }

    return !ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE name = $1", {name}).empty();
}

/**
 * Plain HTTP only when .env allows it
 */
bool ansekai::network::allowed_address(std::string_view name, const Config &config)
{
    if (config.insecure_network)
    {
        return true;
    }

    // A member is known by its own subdomain for good, a new IP only changes what the name points at
    // So no scheme, no IP and at least two labels, a port after the name is fine
    if (name.contains("://") || name.starts_with('['))
    {
        return false;
    }

    std::string_view host = name.substr(0, name.find(':'));
    bool letters = false;
    std::size_t start = 0;
    int labels = 0;

    while (start <= host.size())
    {
        std::size_t dot = host.find('.', start);
        std::string_view label = host.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);

        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-' ||
            !std::ranges::all_of(label, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || letter == '-'; }))
        {
            return false;
        }

        letters = letters || std::ranges::any_of(label, [](char letter) { return std::isalpha(static_cast<unsigned char>(letter)); });
        labels++;

        if (dot == std::string_view::npos)
        {
            break;
        }

        start = dot + 1;
    }

    return labels >= 2 && letters;
}

/**
 * Sign the members of the main that have no certificate for their name, role and region
 */
void ansekai::network::certify_members(Database &database)
{
    auto settings = ansekai::site::settings();

    for (const auto &row : database.query("SELECT name, role, region, certificate, member_key FROM network_members"))
    {
        json known = ansekai::core::parse_json(*row[3]);

        if (certified(known, *row[0], *row[1], *row[2], settings->ticket_public) && certificate_key(known) == *row[4])
        {
            continue;
        }

        std::string certificate = certify(settings->ticket_private, *row[0], *row[1], *row[2], *row[4], known);

        database.query("UPDATE network_members SET certificate = $1 WHERE name = $2", {certificate, *row[0]});

        if (*row[0] == settings->node_name)
        {
            database.query("UPDATE site_settings SET certificate = $1", {certificate});
        }
    }

    ansekai::site::load(database);
}

/**
 * Give one node the keys
 */
void ansekai::network::push_keys_to(Database &database, const std::string &name)
{
    auto answer = homes::call_member(name, "POST", "/api/network/rekey", keys_json(database).dump(), "application/json", homes::ticket("-", "-", name, std::chrono::seconds(60)));

    if (!answer || answer->status != 200)
    {
        std::cerr << name << " didn't take the new keys now, it asks for them by itself" << std::endl;
    }
}

/**
 * Ask the main for the key of gossip
 */
void ansekai::network::refresh_key(Database &database)
{
    auto settings = ansekai::site::settings();

    if (settings->role != "node" || settings->member_secret.empty())
    {
        return;
    }

    auto main = database.query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1");

    if (main.empty())
    {
        return;
    }

    int64_t time = now_seconds();
    json body = {{"name", settings->node_name},
                 {"time", time},
                 {"proof", proof_of(settings->member_secret, settings->network_id, settings->node_name, time)},
                 {"memberKey", settings->member_public},
                 {"office", ansekai::office::papers::shown()},
                 {"signature", settings->member_private.empty() ? "" : ansekai::auth::sign(settings->member_private, keys_text(settings->network_id, settings->node_name, time))}};
    auto [status, text] = post_json(url_of(*main.front()[0]) + "/api/network/key", body.dump());
    json answer = ansekai::core::parse_json(text);

    if (status == 403 && answer.is_object() && text_field(answer, "error") == "removed")
    {
        std::cerr << "the main took this server out of the network" << std::endl;
        return;
    }

    if (status != 200 || !answer.is_object() || text_field(answer, "gossipKey").size() != kGossipKeyBytes * 2 || !answer.contains("removed") || !answer["removed"].is_array())
    {
        return;
    }

    // The name of the main may lead to its old machine for a while, whose keys are of before
    if (!ansekai::office::papers::proven(answer.contains("office") ? answer["office"] : json(), answer_text(settings->node_name, time, text_field(answer, "gossipKey"), text_field(answer, "networkSecret"))))
    {
        return;
    }

    // Only what is new here, most minutes nothing changed
    json removed = json::array();

    for (const auto &name : answer["removed"])
    {
        if (name.is_string() && database.query("SELECT 1 FROM network_removed WHERE name = $1", {name.get<std::string>()}).empty())
        {
            removed.push_back(name);
        }
    }

    json forgotten = json::array();

    for (const auto &member : answer.contains("forgotten") && answer["forgotten"].is_array() ? answer["forgotten"] : json::array())
    {
        if (member.is_object() && !is_forgotten(text_field(member, "key")))
        {
            forgotten.push_back(member);
        }
    }

    std::string network_secret = text_field(answer, "networkSecret");

    if (text_field(answer, "gossipKey") != settings->gossip_key || (!network_secret.empty() && network_secret != settings->network_secret) || !removed.empty() || !forgotten.empty())
    {
        take_key(database, text_field(answer, "gossipKey"), network_secret, removed, forgotten);
    }

    if (answer.contains("scylla") && answer["scylla"].is_object() &&
        (text_field(answer["scylla"], "user") != settings->scylla_user || text_field(answer["scylla"], "password") != settings->scylla_password))
    {
        take_scylla(database, answer);
        ansekai::site::load(database);
        ansekai::scylla::login_changed();
    }

    // The certificate with the key of this server, gossip carries it to the others from the next round on
    // It is checked with the region the main signed: a region renamed here that the main doesn't know yet mustn't keep this server from signing
    if (answer.contains("certificate") && answer["certificate"].is_object() && answer["certificate"].dump() != settings->certificate &&
        certified(answer["certificate"], settings->node_name, "node", text_field(answer["certificate"], "region"), settings->ticket_public) &&
        certificate_key(answer["certificate"]) == settings->member_public)
    {
        database.query("UPDATE site_settings SET certificate = $1", {answer["certificate"].dump()});
        database.query("UPDATE network_members SET certificate = $1 WHERE name = $2", {answer["certificate"].dump(), settings->node_name});
        ansekai::site::load(database);
    }

    // How members call each other comes from the main too
    std::string transport = text_field(answer, "peerTransport");

    if (ansekai::network::peers::transport_from(transport) && transport != ansekai::site::settings()->peer_transport)
    {
        database.query("UPDATE site_settings SET peer_transport = $1", {transport});
        ansekai::site::load(database);
    }
}

/**
 * Give a main from before networks its network, join one from .env
 */
void ansekai::network::start(Database &database, const Config &config)
{
    load_forgotten(database);

    auto settings = ansekai::site::settings();

    if (settings->setup_done && settings->role == "main" && settings->network_id.empty())
    {
        Transaction transaction(database);

        create(database, config, "");
        transaction.commit();
        ansekai::site::load(database);
        settings = ansekai::site::settings();
    }

    // A network from before gossip gets its key and one from before regions its region, the port of gossip may change between starts
    if (settings->setup_done && !settings->network_id.empty())
    {
        std::string region = ansekai::network::clean_region(config.region);

        database.query("UPDATE site_settings SET gossip_key = $1 WHERE gossip_key = ''", {ansekai::site::secrets::seal(ansekai::auth::random_token(kGossipKeyBytes))});

        // A main from before tickets makes its pair, only it ever signs
        if (settings->role == "main" && settings->ticket_private.empty())
        {
            auto keys = ansekai::auth::signing_keys();

            database.query("UPDATE site_settings SET ticket_private = $1, ticket_public = $2", {ansekai::site::secrets::seal(keys.private_key), keys.public_key});
        }

        // Every member signs with a pair of its own, one from before member keys makes it here and the main signs the public half into its certificate
        if (settings->member_private.empty())
        {
            auto own = ansekai::auth::signing_keys();

            database.query("UPDATE site_settings SET member_private = $1, member_public = $2", {ansekai::site::secrets::seal(own.private_key), own.public_key});
        }

        if (settings->role == "main")
        {
            database.query("UPDATE network_members SET member_key = (SELECT member_public FROM site_settings) WHERE name = $1", {settings->node_name});
        }

        database.query("UPDATE site_settings SET region = $1 WHERE region = ''", {region.empty() ? kDefaultRegion : region});
        database.query("UPDATE network_members SET gossip_port = $2::int, status = 'alive', region = (SELECT region FROM site_settings) WHERE name = $1",
                       {settings->node_name, std::to_string(config.gossip_port)});

        // Games from before regions were always here
        database.query("UPDATE games SET home = $1, region = (SELECT region FROM site_settings) WHERE home = ''", {settings->node_name});
        ansekai::site::load(database);

        // The main signs every member it already trusts, a network from before certificates gets them here
        if (settings->role == "main")
        {
            certify_members(database);
        }

        return;
    }

    if (settings->setup_done || config.network_key.empty())
    {
        return;
    }

    // A server that can't join still starts, the setup page of this machine can try again
    auto invite = parse_invite(config.network_key);
    std::string name = trim_name(config.node_name);

    if (!invite || !valid_name(name))
    {
        std::cerr << "ANSEKAI_NETWORK_KEY takes a join code from the network page of the main and ANSEKAI_NODE_NAME the address of this server, it waits for its setup" << std::endl;
        return;
    }

    if (!allowed_address(name, config) || !allowed_address(invite->main, config))
    {
        std::cerr << "members talk over HTTPS, ANSEKAI_INSECURE_NETWORK=true allows plain HTTP on a machine of a developer" << std::endl;
        return;
    }

    std::string region = ansekai::network::clean_region(config.region.empty() ? kDefaultRegion : config.region);
    auto own = ansekai::auth::signing_keys();
    auto answer = join_main(*invite, name, region, config.gossip_port, own);

    if (!answer)
    {
        std::cerr << "joining the network failed: " << answer.error().body << std::endl;
        return;
    }

    store_join(database, *invite, name, region, settings->language, *answer, own);
    std::cout << "joined network " << invite->network << " as " << name << std::endl;
}

/**
 * Make the network of a main
 */
void ansekai::network::create(Database &database, const Config &config, const std::string &region, bool takes_games)
{
    std::string name = own_name(config);
    std::string chosen = clean_region(region.empty() ? config.region : region);

    if (chosen.empty())
    {
        chosen = kDefaultRegion;
    }

    auto keys = ansekai::auth::signing_keys();
    auto own = ansekai::auth::signing_keys();

    database.query("UPDATE site_settings SET network_id = $1, network_secret = $2, node_name = $3, gossip_key = $4, region = $5, ticket_private = $6, ticket_public = $7, "
                   "member_private = $8, member_public = $9 WHERE network_id = ''",
                   {ansekai::auth::random_token(kIdBytes), ansekai::site::secrets::seal(ansekai::auth::random_token(kSecretBytes)), name, ansekai::site::secrets::seal(ansekai::auth::random_token(kGossipKeyBytes)), chosen,
                    ansekai::site::secrets::seal(keys.private_key), keys.public_key, ansekai::site::secrets::seal(own.private_key), own.public_key});
    std::string certificate = certify(keys.private_key, name, "main", chosen, own.public_key);

    database.query("UPDATE site_settings SET certificate = $1", {certificate});
    database.query("INSERT INTO network_members (name, role, gossip_port, region, certificate, member_key, takes_games) VALUES ($1, 'main', $2::int, $3, $4, $5, $6) "
                   "ON CONFLICT (name) DO UPDATE SET role = 'main', gossip_port = $2::int, region = $3, certificate = $4, member_key = $5, takes_games = $6",
                   {name, std::to_string(config.gossip_port), chosen, certificate, own.public_key, takes_games ? "true" : "false"});

    // Games made before the setup were always here
    database.query("UPDATE games SET home = $1, region = $2 WHERE home = ''", {name, chosen});
}

/**
 * The setup of a node
 */
Response ansekai::network::setup_node(const json &body, const Config &config)
{
    auto invite = parse_invite(trim_name(text_field(body, "code")));
    std::string name = trim_name(text_field(body, "name"));

    if (!invite)
    {
        return error_response(400, "invalid_code");
    }

    if (!valid_name(name))
    {
        return error_response(400, "invalid_name");
    }

    // The join carries the keys of the network, they never travel in plain text
    if (!allowed_address(name, config) || !allowed_address(invite->main, config))
    {
        return error_response(400, "insecure_name");
    }

    std::string region = clean_region(text_field(body, "region"));

    if (region.empty())
    {
        return error_response(400, "invalid_region");
    }

    if (body.contains("takesGames") && !body["takesGames"].is_boolean())
    {
        return error_response(400, "invalid_request");
    }

    auto own = ansekai::auth::signing_keys();
    auto answer = join_main(*invite, name, region, config.gossip_port, own, body.value("takesGames", true));

    if (!answer)
    {
        return answer.error();
    }

    if (!store_join(ansekai::db::thread_connection(), *invite, name, region, text_field(body, "language"), *answer, own))
    {
        return error_response(404, "not_found");
    }

    // A main from before the question sends new games here whatever was picked, the setup page says so
    bool takes_games = !answer->contains("takesGames") || (*answer)["takesGames"] != json(false);

    return {.status = 201, .body = json{{"network", invite->network}, {"name", name}, {"members", (*answer)["members"]}, {"takesGames", takes_games}}.dump()};
}

/**
 * Is it the key of this network
 */
bool ansekai::network::is_network_key(std::string_view text)
{
    auto settings = ansekai::site::settings();
    auto key = parse_key(text);

    return key && !settings->network_id.empty() && same(key->id, settings->network_id) && same(key->secret, settings->network_secret);
}

/**
 * Add the routes of /api/network
 */
void ansekai::network::add_routes(Router &router, const Config &config)
{
    router.add("POST", "/api/network/join", [&config](const Request &request) { return join(request, config); }, RouteMode::Blocking);
    router.add("POST", "/api/network/key", [](const Request &request) { return key_for_member(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/rekey", [](const Request &request) { return node_rekey(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/remove", [](const Request &request) { return admin_remove(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/update", [](const Request &request) { return admin_update(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/update", [](const Request &request) { return node_update(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/network", [](const Request &request) { return admin_network(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/invite", [](const Request &request) { return admin_invite(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/renew", [](const Request &request) { return admin_renew(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/uninvite", [](const Request &request) { return admin_uninvite(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/network/databases", [](const Request &request) { return admin_databases(request); }, RouteMode::Blocking);
    router.add("GET", "/api/network/databases", [](const Request &request) { return node_databases(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/lift", [](const Request &request) { return admin_lift(request); }, RouteMode::Blocking);
    router.add("POST", "/api/network/lift", [](const Request &request) { return node_lift(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/scylla", [](const Request &request) { return admin_scylla(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/transport", [](const Request &request) { return admin_transport(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/games", [](const Request &request) { return admin_games(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/setup", [](const Request &request) { return admin_setup(request); }, RouteMode::Blocking);
}
