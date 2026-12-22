#include "ansekai/network/network.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>
#include <netdb.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <set>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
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
constexpr std::string_view kKeyPrefix = "ansekai-net:"; // ansekai-net:<id>:<secret>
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

namespace
{
    struct Key
    {
        std::string id;
        std::string secret;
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

    std::string key_text(const std::string &id, const std::string &secret)
    {
        return std::string(kKeyPrefix) + id + ":" + secret;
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

    // A domain, or an address with its scheme and port when there is no domain yet
    bool valid_name(std::string_view name)
    {
        return !name.empty() && name.size() <= kMaxName &&
               std::ranges::all_of(name, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || std::string_view(".-:/_[]").contains(letter); });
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

    std::vector<std::string> split_seeds(std::string_view text)
    {
        std::vector<std::string> seeds;

        for (auto part : text | std::views::split(','))
        {
            std::string seed = trim_name(std::string(part.begin(), part.end()));

            if (!seed.empty())
            {
                seeds.push_back(std::move(seed));
            }
        }

        return seeds;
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
                               {"certificate", json::parse(*row[5], nullptr, false)}});
        }

        return members;
    }

    uint16_t port_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_unsigned() && field->get<uint64_t>() <= 65535 ? static_cast<uint16_t>(field->get<uint64_t>()) : 0;
    }

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);

        return size * count;
    }

    // Post JSON and get the status with the body, a status of 0 means that nothing answered
    std::pair<long, std::string> post_json(const std::string &url, const std::string &body)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string format = std::string(ansekai::network::protocol::kHeader) + ": " + std::to_string(ansekai::network::protocol::sending());
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(curl_slist_append(nullptr, "Content-Type: application/json"), format.c_str()),
                                                                            curl_slist_free_all);
        std::string answer;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);

        long status = 0;

        if (curl_easy_perform(curl.get()) != CURLE_OK)
        {
            return {0, ""};
        }

        curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);

        return {status, std::move(answer)};
    }

    // Ask the seeds in order until one admits this server, an answer that refuses stops the search because every member would say the same
    std::expected<json, Response> join_through(const std::vector<std::string> &seeds, const Key &key, const std::string &name, const std::string &region,
                                               uint16_t gossip_port, const ansekai::auth::SigningKeys &own)
    {
        std::string request = json{{"key", key_text(key.id, key.secret)}, {"name", name}, {"region", region}, {"gossipPort", gossip_port}, {"protocol", protocol_json()},
                                   {"memberKey", own.public_key}}
                                  .dump();

        for (const auto &seed : seeds)
        {
            auto [status, text] = post_json(ansekai::network::url_of(seed) + "/api/network/join", request);
            json answer = json::parse(text, nullptr, false);

            // The certificate names the key this server made: a seed that passes the request on could leave the key out and keep the secret for later

            if (status == 200 && answer.is_object() && answer.value("network", "") == key.id && answer.contains("members") && answer["members"].is_array() &&
                answer.value("gossipKey", "").size() == kGossipKeyBytes * 2 && answer.value("ticketKey", "").size() == kTicketKeySize &&
                answer.contains("certificate") && ansekai::network::certified(answer["certificate"], name, "node", region, answer.value("ticketKey", "")) &&
                ansekai::network::certificate_key(answer["certificate"]) == own.public_key &&
                answer.value("memberSecret", "").size() == kMemberSecretBytes * 2)
            {
                return answer;
            }

            if (status == 403)
            {
                return std::unexpected(error_response(403, "wrong_key"));
            }

            if (status == 409)
            {
                return std::unexpected(error_response(409, "name_taken"));
            }

            if (status == 426 || (status == 200 && answer.is_object() && !shares_format(answer)))
            {
                return std::unexpected(error_response(426, "protocol_unsupported"));
            }

            if (status == 400)
            {
                return std::unexpected(error_response(400, answer.is_object() ? answer.value("error", "invalid_request") : "invalid_request"));
            }

            std::cerr << "network seed " << seed << " didn't admit this server, status " << status << std::endl;
        }

        return std::unexpected(error_response(502, "seed_unreachable"));
    }

    // Keep the network and its members, the setup is done after this
    bool store_join(Database &database, const Key &key, const std::string &name, const std::string &region, const std::string &language, const json &answer,
                    const ansekai::auth::SigningKeys &own)
    {
        Transaction transaction(database);

        auto rows = database.query("UPDATE site_settings SET setup_done = true, role = 'node', language = $1, network_id = $2, network_secret = $3, node_name = $4, "
                                   "gossip_key = $5, region = $6, ticket_public = $7, certificate = $8, member_secret = $9, member_private = $10, member_public = $11 "
                                   "WHERE setup_done = false RETURNING id",
                                   {language, key.id, ansekai::site::secrets::seal(key.secret), name, ansekai::site::secrets::seal(answer["gossipKey"].get<std::string>()), region, answer["ticketKey"].get<std::string>(),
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

        transaction.commit();
        ansekai::site::load(database);

        return true;
    }

    std::string proof_of(const std::string &secret, const std::string &network, const std::string &name, int64_t time);
    int64_t now_seconds();

    // A public key of Ed25519 as hex, what a member proves it holds
    bool member_key_text(std::string_view text)
    {
        return hex(text, kTicketKeySize);
    }

    // A member admits a new one that shows the key, any member can do it so a seed doesn't have to be the main
    Response join(const Request &request, const Config &config)
    {
        auto settings = ansekai::site::settings();

        if (!settings->setup_done || settings->network_id.empty())
        {
            return error_response(404, "not_found");
        }

        // Only the main signs members, a node passes the join on, so any member still works as a seed
        if (settings->role == "node")
        {
            auto main = ansekai::db::thread_connection().query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1");

            if (main.empty())
            {
                return error_response(503, "main_unreachable");
            }

            auto [status, text] = post_json(ansekai::network::url_of(*main.front()[0]) + "/api/network/join", std::string(request.body));

            return status == 0 ? error_response(503, "main_unreachable") : Response{.status = static_cast<int>(status), .body = text};
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto key = parse_key(text_field(body, "key"));
        std::string name = trim_name(text_field(body, "name"));

        if (!key || !same(key->id, settings->network_id) || !same(key->secret, settings->network_secret))
        {
            return error_response(403, "wrong_key");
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

        auto &database = ansekai::db::thread_connection();

        if (!database.query("SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
        {
            return error_response(409, "name_removed");
        }

        // A build from before member keys sends none, its certificate has none and the others take its word as before:
        // only while the network still reads their first format, past it every member signs with a key of its own
        std::string member_key = text_field(body, "memberKey");

        if (member_key.empty() ? !ansekai::network::protocol::readable(1) : !member_key_text(member_key))
        {
            return error_response(400, "invalid_member_key");
        }

        // A name that is taken is the same node only when it proves it with the secret of that node, the key of the network alone would let
        // anyone who has it take the place of a member: its certificate, its key and the calls the others make to it
        auto taken = database.query("SELECT secret, COALESCE(member_key, '') FROM network_members WHERE name = $1", {name});

        if (!taken.empty())
        {
            int64_t time = body.contains("time") && body["time"].is_number_integer() ? body["time"].get<int64_t>() : 0;

            if (name == settings->node_name || taken.front()[0]->empty() || std::abs(time - now_seconds()) > kMaxProofAge ||
                !same(text_field(body, "proof"), proof_of(ansekai::site::secrets::open(*taken.front()[0]), settings->network_id, name, time)))
            {
                return error_response(409, "name_taken");
            }

            // The secret went through the seed the member joined with, its private key never left it: a join under a name with a key is signed by it,
            // like a new key on /api/network/key. With the same key and the secret alone the seed got a new secret and kept the member out
            const std::string &kept_key = *taken.front()[1];

            if (!kept_key.empty() &&
                !ansekai::auth::verify_signature(kept_key, "member-key\n" + settings->network_id + "\n" + name + "\n" + std::to_string(time) + "\n" + member_key,
                                                 text_field(body, "keySignature")))
            {
                return error_response(403, "key_signature");
            }
        }

        // The member proves who it is to the main with this secret later, like when the key of gossip changes
        std::string certificate = ansekai::network::certify(settings->ticket_private, name, "node", region, member_key);
        std::string secret = ansekai::auth::random_token(kMemberSecretBytes);
        uint16_t gossip_port = port_field(body, "gossipPort");
        auto rows = database.query("INSERT INTO network_members (name, role, gossip_port, region, certificate, secret, member_key) "
                                   "VALUES ($1, 'node', $2::int, $3, $4, $5, $6) "
                                   "ON CONFLICT (name) DO UPDATE SET last_seen = now(), status = 'alive', region = $3, certificate = $4, secret = $5, member_key = $6, "
                                   "gossip_port = CASE WHEN $2::int = 0 THEN network_members.gossip_port ELSE $2::int END "
                                   "WHERE network_members.role = 'node' RETURNING name",
                                   {name, std::to_string(gossip_port), region, certificate, ansekai::site::secrets::seal(secret), member_key});

        if (rows.empty())
        {
            return error_response(409, "name_taken");
        }

        ansekai::network::gossip::admit(name, "node", region, gossip_port, certificate);

        // The answer goes only to a server that showed the key, the key of gossip lets it talk to the others
        return {.body = json{{"network", settings->network_id},
                             {"gossipKey", settings->gossip_key},
                             {"ticketKey", settings->ticket_public},
                             {"certificate", json::parse(certificate)},
                             {"memberSecret", secret},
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

        for (auto &member : members)
        {
            auto found = health.find(member["name"].get<std::string>());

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

        // The network speaks the newest format every member reads, an old member holds everyone back until it is updated
        return {.body = json{{"network", settings->network_id},
                             {"key", key_text(settings->network_id, settings->network_secret)},
                             {"name", settings->node_name},
                             {"region", settings->region},
                             {"format", ansekai::network::protocol::sending()},
                             {"newestFormat", ansekai::network::protocol::kNewest},
                             {"transport", settings->peer_transport},
                             {"transports", transports_json()},
                             {"members", members}}
                            .dump()};
    }

    // The main picks how members call each other, the nodes learn it the next time they ask for the key of gossip
    Response admin_transport(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);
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

    // What the setup asked, but the admin account: the language, who opens the site, the landing page, the region and the name
    // A new region only renames the region of this server and of its games, nothing moves
    Response admin_setup(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = json::parse(request.body, nullptr, false);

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

    json removed_names(Database &database)
    {
        json names = json::array();

        for (const auto &row : database.query("SELECT name FROM network_removed ORDER BY removed_at"))
        {
            names.push_back(*row[0]);
        }

        return names;
    }

    // A new key of gossip, the key of the network and the names that are out, from the main, on a node
    // A node keeps the key of the network for its releases, it asks for them with it; empty is a main from before it told it
    void take_key(Database &database, const std::string &gossip_key, const std::string &network_secret, const json &removed)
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
                database.query("INSERT INTO network_removed (name) VALUES ($1) ON CONFLICT DO NOTHING", {name.get<std::string>()});
                database.query("DELETE FROM network_members WHERE name = $1", {name.get<std::string>()});
                ansekai::network::gossip::forget(name.get<std::string>());
            }
        }

        transaction.commit();
        ansekai::site::load(database);
    }

    // The main tells a node about a new key at once, a node that was away asks for it itself
    Response node_rekey(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        json body = json::parse(request.body, nullptr, false);

        if (ansekai::site::settings()->role != "node" || !ticket || ticket->user != "-" || ticket->game != "-")
        {
            return error_response(404, "not_found");
        }

        if (!body.is_object() || text_field(body, "gossipKey").size() != kGossipKeyBytes * 2 || !body.contains("removed") || !body["removed"].is_array())
        {
            return error_response(400, "invalid_request");
        }

        take_key(ansekai::db::thread_connection(), text_field(body, "gossipKey"), text_field(body, "networkSecret"), body["removed"]);

        return {.body = "{}"};
    }

    // The main moves the deadline of the update of this node, the admin asked for it
    Response node_update(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);
        json body = json::parse(request.body, nullptr, false);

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
        json body = json::parse(request.body, nullptr, false);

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

        auto rows = database.query("SELECT secret, role, region, member_key, certificate FROM network_members WHERE name = $1 AND secret <> ''", {name});

        if (rows.empty() || std::abs(time - now_seconds()) > kMaxProofAge || !same(text_field(body, "proof"), proof_of(ansekai::site::secrets::open(*rows.front()[0]), settings->network_id, name, time)))
        {
            return error_response(403, "wrong_proof");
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
            certificate = ansekai::network::certify(settings->ticket_private, name, *rows.front()[1], *rows.front()[2], member_key);
            database.query("UPDATE network_members SET member_key = $1, certificate = $2 WHERE name = $3", {member_key, certificate, name});
        }

        return {.body = json{{"gossipKey", settings->gossip_key},
                             {"networkSecret", settings->network_secret},
                             {"removed", removed_names(database)},
                             {"peerTransport", settings->peer_transport},
                             {"certificate", json::parse(certificate, nullptr, false)}}
                            .dump()};
    }

    // Every node gets the keys now, a node that doesn't answer asks for them itself within a minute
    void push_keys(Database &database)
    {
        auto settings = ansekai::site::settings();
        json push = {{"gossipKey", settings->gossip_key}, {"networkSecret", settings->network_secret}, {"removed", removed_names(database)}};

        for (const auto &row : database.query("SELECT name FROM network_members WHERE role = 'node'"))
        {
            auto answer = ansekai::network::homes::call_member(*row[0], "POST", "/api/network/rekey", push.dump(), "application/json",
                                                               ansekai::network::homes::ticket("-", "-", *row[0], std::chrono::seconds(60)));

            if (!answer || answer->status != 200)
            {
                std::cerr << *row[0] << " didn't take the new keys now, it asks for them by itself" << std::endl;
            }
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

        json body = json::parse(request.body, nullptr, false);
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

        json body = json::parse(request.body, nullptr, false);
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

            if (!forget)
            {
                database.query("INSERT INTO network_removed (name) VALUES ($1) ON CONFLICT DO NOTHING", {name});
            }

            database.query("DELETE FROM network_members WHERE name = $1", {name});
            database.query("UPDATE site_settings SET gossip_key = $1, network_secret = $2", {ansekai::site::secrets::seal(ansekai::auth::random_token(kGossipKeyBytes)), ansekai::site::secrets::seal(ansekai::auth::random_token(kSecretBytes))});
            transaction.commit();
        }

        ansekai::site::load(database);

        if (forget)
        {
            ansekai::network::gossip::drop(name);
        }
        else
        {
            ansekai::network::gossip::forget(name);
        }

        push_keys(database);

        auto games = database.query("SELECT count(*) FROM games WHERE home = $1", {name});

        return {.body = json{{"removed", name}, {"games", std::stoll(*games.front()[0])}}.dump()};
    }

    // Members that joined stay, only a new member needs the new key; the nodes get it too, they ask for releases with it
    Response admin_rotate(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        std::string secret = ansekai::auth::random_token(kSecretBytes);

        database.query("UPDATE site_settings SET network_secret = $1", {ansekai::site::secrets::seal(secret)});
        ansekai::site::load(database);
        push_keys(database);

        return {.body = json{{"key", key_text(ansekai::site::settings()->network_id, secret)}}.dump()};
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

    // Every address a member name points to, v4 and v6: the firewall must know the one the member calls from
    void addresses_of(const std::string &name, std::set<std::string> &into)
    {
        std::string_view host = name;

        if (std::size_t scheme = host.find("://"); scheme != std::string_view::npos)
        {
            host.remove_prefix(scheme + 3);
        }

        host = host.substr(0, host.find('/'));
        host = host.starts_with('[') ? host.substr(1, host.find(']') - 1) : host.substr(0, host.find(':'));

        addrinfo hints{};
        addrinfo *found = nullptr;

        hints.ai_socktype = SOCK_DGRAM;

        if (getaddrinfo(std::string(host).c_str(), nullptr, &hints, &found) != 0)
        {
            return;
        }

        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(found, freeaddrinfo);

        for (addrinfo *entry = found; entry != nullptr; entry = entry->ai_next)
        {
            char text[NI_MAXHOST];

            if (getnameinfo(entry->ai_addr, entry->ai_addrlen, text, sizeof(text), nullptr, 0, NI_NUMERICHOST) == 0)
            {
                into.insert(text);
            }
        }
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
 * Write the addresses of the other members
 */
void ansekai::network::write_members(Database &database)
{
    auto settings = ansekai::site::settings();

    if (members_file.empty() || settings->network_id.empty())
    {
        return;
    }

    std::set<std::string> addresses;

    for (const auto &row : database.query("SELECT name FROM network_members WHERE name <> $1", {settings->node_name}))
    {
        addresses_of(*row[0], addresses);
    }

    std::string text = "# The addresses of the other members of the network, the server writes them and ansekai-firewall opens its ports to them\n";

    for (const std::string &address : addresses)
    {
        text += address + "\n";
    }

    // Most minutes nothing changed, the file and its time stay
    if (std::ifstream current(members_file); current)
    {
        std::string before((std::istreambuf_iterator<char>(current)), std::istreambuf_iterator<char>());

        if (before == text)
        {
            return;
        }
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
std::string ansekai::network::certify(const std::string &private_key, const std::string &name, const std::string &role, const std::string &region, const std::string &key)
{
    int64_t issued = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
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
    if (!certificate.is_object() || certificate.value("name", "") != name || certificate.value("role", "") != role || certificate.value("region", "") != region ||
        !certificate.contains("issued") || !certificate["issued"].is_number_integer() || public_key.empty())
    {
        return false;
    }

    std::string text = std::string(kCertificatePrefix) + "\n" + name + "\n" + role + "\n" + region + "\n" + std::to_string(certificate["issued"].get<int64_t>());

    if (!ansekai::auth::verify_signature(public_key, text, certificate.value("signature", "")))
    {
        return false;
    }

    // A key nobody signed makes the certificate no certificate, not one without a key
    if (certificate.contains("key"))
    {
        std::string key = certificate_key(certificate);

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

    return rows.empty() ? "" : certificate_key(json::parse(*rows.front()[0], nullptr, false));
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
        json known = json::parse(*row[3], nullptr, false);

        if (certified(known, *row[0], *row[1], *row[2], settings->ticket_public) && certificate_key(known) == *row[4])
        {
            continue;
        }

        std::string certificate = certify(settings->ticket_private, *row[0], *row[1], *row[2], *row[4]);

        database.query("UPDATE network_members SET certificate = $1 WHERE name = $2", {certificate, *row[0]});

        if (*row[0] == settings->node_name)
        {
            database.query("UPDATE site_settings SET certificate = $1", {certificate});
        }
    }

    ansekai::site::load(database);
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
                 {"memberKey", settings->member_public}};
    auto [status, text] = post_json(url_of(*main.front()[0]) + "/api/network/key", body.dump());
    json answer = json::parse(text, nullptr, false);

    if (status == 403 && answer.is_object() && answer.value("error", "") == "removed")
    {
        std::cerr << "the main took this server out of the network" << std::endl;
        return;
    }

    if (status != 200 || !answer.is_object() || text_field(answer, "gossipKey").size() != kGossipKeyBytes * 2 || !answer.contains("removed") || !answer["removed"].is_array())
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

    std::string network_secret = text_field(answer, "networkSecret");

    if (text_field(answer, "gossipKey") != settings->gossip_key || (!network_secret.empty() && network_secret != settings->network_secret) || !removed.empty())
    {
        take_key(database, text_field(answer, "gossipKey"), network_secret, removed);
    }

    // The certificate with the key of this server, gossip carries it to the others from the next round on
    // It is checked with the region the main signed: a region renamed here that the main doesn't know yet mustn't keep this server from signing
    if (answer.contains("certificate") && answer["certificate"].is_object() && answer["certificate"].dump() != settings->certificate &&
        certified(answer["certificate"], settings->node_name, "node", answer["certificate"].value("region", ""), settings->ticket_public) &&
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
    auto key = parse_key(config.network_key);
    std::string name = trim_name(config.node_name);

    if (!key || !valid_name(name))
    {
        std::cerr << "ANSEKAI_NETWORK_KEY needs a valid key and ANSEKAI_NODE_NAME, this server waits for its setup" << std::endl;
        return;
    }

    auto seeds = split_seeds(config.network_seeds);

    if (!allowed_address(name, config) || !std::ranges::all_of(seeds, [&config](const std::string &seed) { return allowed_address(seed, config); }))
    {
        std::cerr << "members talk over HTTPS, ANSEKAI_INSECURE_NETWORK=true allows plain HTTP on a machine of a developer" << std::endl;
        return;
    }

    std::string region = ansekai::network::clean_region(config.region.empty() ? kDefaultRegion : config.region);
    auto own = ansekai::auth::signing_keys();
    auto answer = join_through(seeds, *key, name, region, config.gossip_port, own);

    if (!answer)
    {
        std::cerr << "joining the network failed: " << answer.error().body << std::endl;
        return;
    }

    store_join(database, *key, name, region, settings->language, *answer, own);
    std::cout << "joined network " << key->id << " as " << name << std::endl;
}

/**
 * Make the network of a main
 */
void ansekai::network::create(Database &database, const Config &config, const std::string &region)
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
    database.query("INSERT INTO network_members (name, role, gossip_port, region, certificate, member_key) VALUES ($1, 'main', $2::int, $3, $4, $5) "
                   "ON CONFLICT (name) DO UPDATE SET role = 'main', gossip_port = $2::int, region = $3, certificate = $4, member_key = $5",
                   {name, std::to_string(config.gossip_port), chosen, certificate, own.public_key});

    // Games made before the setup were always here
    database.query("UPDATE games SET home = $1, region = $2 WHERE home = ''", {name, chosen});
}

/**
 * The setup of a node
 */
Response ansekai::network::setup_node(const json &body, const Config &config)
{
    auto key = parse_key(text_field(body, "key"));
    std::string name = trim_name(text_field(body, "name"));
    std::vector<std::string> seeds = split_seeds(text_field(body, "seed"));

    if (!key)
    {
        return error_response(400, "invalid_key");
    }

    if (!valid_name(name))
    {
        return error_response(400, "invalid_name");
    }

    if (seeds.empty() || !std::ranges::all_of(seeds, valid_name))
    {
        return error_response(400, "invalid_seed");
    }

    // The join carries the keys of the network, they never travel in plain text
    if (!allowed_address(name, config))
    {
        return error_response(400, "insecure_name");
    }

    if (!std::ranges::all_of(seeds, [&config](const std::string &seed) { return allowed_address(seed, config); }))
    {
        return error_response(400, "insecure_seed");
    }

    std::string region = clean_region(text_field(body, "region"));

    if (region.empty())
    {
        return error_response(400, "invalid_region");
    }

    auto own = ansekai::auth::signing_keys();
    auto answer = join_through(seeds, *key, name, region, config.gossip_port, own);

    if (!answer)
    {
        return answer.error();
    }

    if (!store_join(ansekai::db::thread_connection(), *key, name, region, text_field(body, "language"), *answer, own))
    {
        return error_response(404, "not_found");
    }

    return {.status = 201, .body = json{{"network", key->id}, {"name", name}, {"members", (*answer)["members"]}}.dump()};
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
    router.add("POST", "/api/admin/network/rotate", [](const Request &request) { return admin_rotate(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/network/transport", [](const Request &request) { return admin_transport(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/setup", [](const Request &request) { return admin_setup(request); }, RouteMode::Blocking);
}
