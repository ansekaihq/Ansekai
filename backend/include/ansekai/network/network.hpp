#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ansekai::network
{
    // Remember where the addresses of the members go
    void configure(const core::Config &config);

    // The addresses a member answered this server from, signed, and when in seconds since 1970
    using Answered = std::map<std::string, int64_t>;

    // An ip as the firewall takes it, ::ffff:10.0.0.1 is 10.0.0.1
    std::string plain_ip(const std::string &ip);

    // Only the last few of the last day stay, whatever a member or a clock says
    void trim_answered(Answered &answered, int64_t now);

    // As network_members.addresses keeps them, with a mark of the key of gossip they answered under. Under another key none of them counts:
    // the key changes when a server is taken out, and what that one could have made up goes with it
    std::string answered_text(const Answered &answered, const std::string &gossip_key);
    Answered answered_from(const std::string &text, const std::string &gossip_key, int64_t now);

    // Write the addresses of every other member, ansekai-firewall of root opens gossip and the calls of members to them.
    // A server that joins later is let in within a minute on every member, nobody lists addresses by hand
    // A name server that doesn't answer, or gives another address for a moment, closes nothing: an address stays for a while after it was seen last
    void write_members(db::Database &database);

    // The addresses of a member that stay open, from the ones it was seen at and when, and the ones the name server gave now, nothing when it didn't answer.
    // Listed are the addresses of all members from before this process started: they stay for a member
    // nothing else is known of, until the name server answers
    std::set<std::string> open_addresses(std::map<std::string, std::chrono::steady_clock::time_point> &seen, const std::optional<std::vector<std::string>> &found,
                                         const std::vector<std::string> &listed, std::chrono::steady_clock::time_point now);

    // And the ones it answered from in the last day although its name leads somewhere else now. None while it answers where its name leads
    std::set<std::string> answering_elsewhere(const Answered &answered, const std::optional<std::vector<std::string>> &found);

    // Run at start, after the settings are loaded
    // A main from before networks gets one, a new server with a join code in .env joins without the setup page
    void start(db::Database &database, const core::Config &config);

    // Make the network of a main that was just set up, inside the transaction of the setup
    // The region comes from the setup, empty takes the one of .env, and so does whether new games open on this server
    void create(db::Database &database, const core::Config &config, const std::string &region, bool takes_games = true);

    // The address of a member, a bare name is a domain behind TLS
    std::string url_of(const std::string &name);

    // A region as people write it, like Europe or Türkiye (İstanbul), empty means that it can't be one
    std::string clean_region(const std::string &text);

    // A certificate of the main for a member as JSON text: its name, role and region with the time, signed with the private key of tickets
    // With the key of the member in it, the public half of the pair the member signs gossip and its calls with
    // The one it had before, when there was one: the new one is always the later one, whatever the clock says
    std::string certify(const std::string &private_key, const std::string &name, const std::string &role, const std::string &region, const std::string &key = "",
                        const nlohmann::json &before = nullptr);

    // Is it a certificate of the main for exactly this member, a member nobody signed is no member
    bool certified(const nlohmann::json &certificate, const std::string &name, const std::string &role, const std::string &region, const std::string &public_key);

    // The key of the member in a certificate that was checked, empty for a member from before member keys
    std::string certificate_key(const nlohmann::json &certificate);

    // The key a member signs with as far as this server knows, empty while it has none: then it still speaks as members did before
    std::string member_key(const std::string &name);

    // Is the name one of the network: gossip heard it or the database kept it
    bool known_member(const std::string &name);

    // Members talk over HTTPS and are known by their own subdomain for good, like eu-1.example.com
    // An IP or plain HTTP only when .env allows it for a machine of a developer
    bool allowed_address(std::string_view name, const core::Config &config);

    // On the main: sign every member whose certificate is missing or old, like after its region got a new name
    void certify_members(db::Database &database);

    // On the main: give one node the keys of the network and the names that are out, like after the main came back with new ones
    void push_keys_to(db::Database &database, const std::string &name);

    // On a node: ask the main for the key of gossip and the names it took out, the secret of this node proves who asks
    void refresh_key(db::Database &database);

    // The setup of a node: join with a code the admin of the main made and keep what the main tells, the body is the one of the setup page
    http::Response setup_node(const nlohmann::json &body, const core::Config &config);

    // Is it the key of this network, every member knows it and shows it when it asks for a release. It lets nobody join
    bool is_network_key(std::string_view text);

    // Add the routes of /api/network and of the network page of the admin side, the config must live as long as the router
    void add_routes(http::Router &router, const core::Config &config);
} // namespace ansekai::network
