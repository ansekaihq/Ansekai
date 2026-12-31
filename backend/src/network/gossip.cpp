#include "ansekai/network/gossip.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/sockets.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/site/site.hpp"

#include "tsunagi/tsunagi.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <unordered_set>
#include <utility>
#include <stop_token>
#include <thread>
#include <vector>

/**
 * Usings
 */
using ansekai::core::Config;
using ansekai::network::gossip::Health;
using tsunagi::net::Address;
using tsunagi::net::udp::UdpSocket;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kProbePeriod(1);               // One member gets a ping every period
constexpr std::chrono::milliseconds kAckTimeout(400);         // Then others are asked to try, one bad link doesn't make a member suspect
constexpr std::chrono::seconds kSuspectTimeout(5);            // A suspect that doesn't answer for this long is dead
constexpr std::chrono::seconds kSyncPeriod(30);               // Every member trades the whole list with one other, news that got lost comes back
constexpr std::size_t kIndirectProbes = 3;
constexpr uint64_t kDeadProbeEvery = 5;                       // Every fifth round pings a dead member, it may be back
constexpr std::size_t kMaxPacket = 1400;                      // Fits in one frame of most links
constexpr std::size_t kMaxAsked = 8;                          // Names a member asks for in one packet
constexpr std::size_t kMaxSoftware = 64;                      // Letters of the name of a build
constexpr std::chrono::seconds kLookupTimeout(5);             // For a name server
constexpr std::chrono::seconds kSilent(30);                   // This server heard nothing from a member for this long, whatever the others say about it
constexpr std::chrono::seconds kLookAgain(20);                // Then its name is looked up this often, it may have moved
constexpr std::chrono::minutes kLookAtAll(10);                // And of one it hears, it may be somewhere else than its name leads
constexpr Clock::time_point kNever(-std::chrono::hours(24));  // Before the clock began, a machine that just started counts from zero
constexpr std::chrono::seconds kTryTime(1);                   // The addresses of a member have this long to answer beside each other
constexpr std::size_t kMaxTries = 8;                          // Addresses of a member that are asked at once
constexpr std::size_t kMaxNamed = 3;                          // Addresses of a name that are looked at
constexpr int64_t kWriteAnswered = 5 * 60;                    // Seconds, an address that answers all the time is written down this often
constexpr uint64_t kUnwritten = 1000;                         // Incarnations of the last run that may not have reached the database
constexpr int64_t kMaxAhead = 7 * 24 * 60 * 60 * 1000LL;      // A clock that was wrong by more than a week isn't believed when others tell about it
constexpr uint64_t kHighest = uint64_t{1} << 62;              // No clock ever gives a number like this, the database keeps the ones below it
constexpr std::size_t kMacSize = 16;
constexpr std::size_t kSignatureSize = 128;                   // Ed25519 as hex, a member signs each packet of the second format with its own key
constexpr int64_t kMaxSkew = 60'000;                          // An older packet is a replay or a clock that is too far off
constexpr std::chrono::seconds kAccusationWindow(30);  // Two members must say a member is down within this time before others take it
constexpr std::size_t kAccusers = 2;
constexpr std::chrono::minutes kOldKeyFor(2);            // After a new key the old one still opens packets that were on their way
constexpr std::size_t kMaxSeen = 200'000;                // Packets remembered against replays, a minute of them
constexpr std::chrono::seconds kTellErrors(10);          // Errors of the socket in the log at most this often
constexpr unsigned kEntries = 256;
constexpr unsigned kBufferCount = 64;
constexpr unsigned kBufferSize = 4096;

namespace
{
    namespace sockets = ansekai::network::sockets;

    enum class Status
    {
        Alive,
        Suspect,
        Dead
    };

    // An address a member may be at, it got a ping of its own
    struct Try
    {
        Address address;
        uint64_t seq;
        bool answered = false;
    };

    struct Member
    {
        std::string role;
        std::string region;
        uint16_t port = 0;
        Status status = Status::Alive;
        uint64_t incarnation = 0; // Only the member raises it, a higher one is newer news about it
        std::optional<Address> address;                     // Where it is pinged
        std::vector<Address> named;                         // Where its name leads, as the name server said last
        std::vector<Try> tries;                             // Other addresses that were asked beside the one above, settle() picks one
        Clock::time_point tried;
        ansekai::network::Answered answered;                // Where it answered a ping of this server, the firewall keeps these open
        std::optional<std::future<sockets::Found>> lookup;  // Its name, on its way
        Clock::time_point looked = kNever;
        Clock::time_point heard = kNever;                   // Its last packet
        bool greet = false;                                 // Known from before the start, it gets the whole list once it has an address
        Clock::time_point suspect_since;
        int64_t last_seen = 0;
        std::string certificate;                            // JSON, the main signed its name, role and region
        std::string key;                                    // From the certificate, empty for a member from before member keys
        std::string stamp;                                  // Its own signature on its last alive, passed on with the news
        std::map<std::string, Clock::time_point> accusers;  // Members that said it is down, and when
        std::string software;                               // The build it runs and the formats it reads, as it told
        int oldest = 0;
        int newest = 0;
        std::string holds;                                  // The certificate of this server it surely has, it answered a packet with it
        uint16_t peer = 0;                                  // Where it takes calls of members over TCP and QUIC, as it told
        int64_t update = 0;                                 // The deadline of its update, 0 when it isn't updating, as it told
        int64_t rooms = 0;
    };

    // One fact about a member, the newest one wins
    struct Update
    {
        std::string name;
        std::string role;
        std::string region;
        uint16_t port;
        Status status;
        uint64_t incarnation;
        std::string certificate = {}; // Empty when the receiver is expected to know the member already
        std::string software = {};    // Only a member itself tells its build and the formats it reads
        int oldest = 0;
        int newest = 0;
        uint16_t peer = 0;            // And its port for calls of members
        int64_t update = 0;           // And whether it updates, with the rooms it has left
        int64_t rooms = 0;
        std::string stamp = {};       // The member signed that it is alive at this incarnation, nobody else can say it for it
    };

    struct Broadcast
    {
        Update update;
        std::size_t sent = 0;
    };

    // A ping sent for another member, its answer goes back to that member
    struct Relay
    {
        Address requester;
        std::string name;
        uint64_t seq;
        Clock::time_point started;
    };

    // Blocking work, the database and DNS, kept away from the loop
    class Worker
    {
    public:
        Worker() : thread_([this](std::stop_token stop) { work(stop); })
        {
        }

        void push(std::function<void()> task)
        {
            {
                std::scoped_lock lock(mutex_);
                tasks_.push_back(std::move(task));
            }

            ready_.notify_one();
        }

    private:
        void work(std::stop_token stop)
        {
            while (true)
            {
                std::function<void()> task;

                {
                    std::unique_lock lock(mutex_);

                    if (!ready_.wait(lock, stop, [this] { return !tasks_.empty(); }))
                    {
                        return;
                    }

                    task = std::move(tasks_.front());
                    tasks_.pop_front();
                }

                try
                {
                    task();
                }
                catch (const std::exception &error)
                {
                    std::cerr << "gossip work failed: " << error.what() << std::endl;
                }
            }
        }

        std::mutex mutex_;
        std::condition_variable_any ready_;
        std::deque<std::function<void()>> tasks_;
        std::jthread thread_; // Last, it stops before the queue goes away
    };

    struct State
    {
        tsunagi::Loop &loop;
        UdpSocket &socket;
        tsunagi::Timer &indirect;
        Worker &worker;
        bool v6;
        bool ready = false;
        bool starting = false;         // The database is asked for what this server remembers
        std::string name = {};
        std::string role = {};
        std::string network = {};
        std::string key = {};
        std::string region = {};
        std::string certificate = {};
        std::string public_key = {};   // Of the main, every certificate is checked with it
        std::string private_key = {};  // Of this server, it signs packets and stamps
        bool signs = false;            // Its certificate carries its key, so the others check what it signs
        std::string stamp = {};        // Of the current incarnation and port
        uint64_t stamped = 0;
        uint16_t port = 0;             // The port of gossip of this server
        uint16_t peer = 0;             // The port of this server for calls of members
        std::string previous_key = {}; // The key of gossip before the last change
        Clock::time_point previous_until = {};
        std::set<std::string> removed = {}; // Names the main took out
        std::unordered_set<std::string> seen = {};
        std::deque<std::pair<Clock::time_point, std::string>> seen_order = {};
        std::vector<Update> admitted = {}; // Members admitted over HTTP before this server was ready, taken when it is
        uint64_t incarnation = 0;
        std::map<std::string, Member> members = {}; // Every member but this one
        std::vector<Broadcast> broadcasts = {};
        std::vector<std::string> order = {}; // Members are pinged in a shuffled order, each one within a round of the list
        std::size_t next = 0;
        uint64_t rounds = 0;
        uint64_t seq = 0;              // Begins somewhere else on every server: the answer to the ping of another one is no answer here
        std::optional<std::pair<std::string, uint64_t>> probe = {};
        Address probed_at = {};        // Where the ping of the probe went
        std::string probed_with = {};  // The certificate of this server in the ping of the probe, empty when it went without
        bool acked = false;
        std::map<uint64_t, Relay> relays = {};
        std::mt19937_64 random{std::random_device{}()};
    };

    std::mutex shared_mutex;
    tsunagi::Loop *active_loop = nullptr;
    State *active_state = nullptr;
    std::map<std::string, Health> published;

    int64_t now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    const char *status_text(Status status)
    {
        return status == Status::Alive ? "alive" : status == Status::Suspect ? "suspect" : "dead";
    }

    std::optional<Status> parse_status(std::string_view text)
    {
        if (text == "alive")
        {
            return Status::Alive;
        }

        if (text == "suspect")
        {
            return Status::Suspect;
        }

        if (text == "dead")
        {
            return Status::Dead;
        }

        return std::nullopt;
    }

    json update_json(const Update &update)
    {
        json value = {{"n", update.name}, {"r", update.role}, {"g", update.region}, {"p", update.port}, {"s", status_text(update.status)}, {"i", update.incarnation}};

        if (!update.certificate.empty())
        {
            value["c"] = ansekai::core::parse_json(update.certificate);
        }

        if (!update.stamp.empty())
        {
            value["k"] = update.stamp;
        }

        if (update.newest != 0)
        {
            value["v"] = {{"software", update.software}, {"oldest", update.oldest}, {"newest", update.newest}, {"peer", update.peer}};

            // A member from before updates says nothing and reads past it
            if (update.update != 0)
            {
                value["v"]["update"] = update.update;
                value["v"]["rooms"] = update.rooms;
            }
        }

        return value;
    }

    std::optional<Update> parse_update(const json &value)
    {
        if (!value.is_object() || !value.contains("n") || !value["n"].is_string() || !value.contains("r") || !value["r"].is_string() ||
            !value.contains("p") || !value["p"].is_number_unsigned() || !value.contains("s") || !value["s"].is_string() ||
            !value.contains("i") || !value["i"].is_number_unsigned())
        {
            return std::nullopt;
        }

        auto status = parse_status(value["s"].get<std::string>());
        std::string region = value.contains("g") && value["g"].is_string() ? value["g"].get<std::string>() : "";
        std::string role = value["r"].get<std::string>();
        uint64_t port = value["p"].get<uint64_t>();

        if (!status || (role != "main" && role != "node") || port > 65535 || value["n"].get<std::string>().empty())
        {
            return std::nullopt;
        }

        std::string certificate = value.contains("c") && value["c"].is_object() ? value["c"].dump() : "";
        Update update{value["n"].get<std::string>(), role, region, static_cast<uint16_t>(port), *status, value["i"].get<uint64_t>(), certificate};

        if (value.contains("k") && value["k"].is_string() && value["k"].get_ref<const std::string &>().size() == kSignatureSize)
        {
            update.stamp = value["k"].get<std::string>();
        }

        if (value.contains("v") && value["v"].is_object())
        {
            const json &build = value["v"];

            update.software = build.contains("software") && build["software"].is_string() ? ansekai::core::start_of(build["software"].get_ref<const std::string &>(), kMaxSoftware) : "";
            update.oldest = build.contains("oldest") && build["oldest"].is_number_integer() ? build["oldest"].get<int>() : 0;
            update.newest = build.contains("newest") && build["newest"].is_number_integer() ? build["newest"].get<int>() : 0;
            update.peer = build.contains("peer") && build["peer"].is_number_unsigned() && build["peer"].get<uint64_t>() <= 65535 ? build["peer"].get<uint16_t>() : 0;
            update.update = build.contains("update") && build["update"].is_number_integer() ? build["update"].get<int64_t>() : 0;
            update.rooms = build.contains("rooms") && build["rooms"].is_number_integer() ? build["rooms"].get<int64_t>() : 0;
        }

        return update;
    }

    // A number from a clock that was wrong by a lot, or one that is made up
    bool far_ahead(uint64_t incarnation)
    {
        return incarnation >= static_cast<uint64_t>(now_ms() + kMaxAhead);
    }

    // What a member signs to say that it is alive, its port in it so nobody sends the others somewhere else
    std::string stamp_text(const State &state, const std::string &name, uint64_t incarnation, uint16_t port)
    {
        return "ansekai-alive\n" + state.network + "\n" + name + "\n" + std::to_string(incarnation) + "\n" + std::to_string(port);
    }

    Update self_update(State &state, uint16_t port)
    {
        auto updating = ansekai::network::updating::state();

        if (state.signs && (state.stamp.empty() || state.stamped != state.incarnation))
        {
            state.stamp = ansekai::auth::sign(state.private_key, stamp_text(state, state.name, state.incarnation, port));
            state.stamped = state.incarnation;
        }

        return {state.name,        state.role, state.region, port, Status::Alive, state.incarnation, state.certificate, ansekai::network::protocol::software(),
                ansekai::network::protocol::kOldest, ansekai::network::protocol::kNewest, state.peer, updating.active ? updating.deadline : 0, updating.rooms,
                state.signs ? state.stamp : ""};
    }

    // The host part of a name like n1.example.com, http://10.0.0.5:4000 or https://[::1]:4000
    std::string host_of(std::string_view name)
    {
        if (std::size_t scheme = name.find("://"); scheme != std::string_view::npos)
        {
            name.remove_prefix(scheme + 3);
        }

        name = name.substr(0, name.find('/'));

        if (name.starts_with('['))
        {
            return std::string(name.substr(1, name.find(']') - 1));
        }

        return std::string(name.substr(0, name.find(':')));
    }

    bool same(const Address &left, const Address &right)
    {
        return left.port() == right.port() && left.v6() == right.v6() && left.ip() == right.ip();
    }

    bool is_named(const Member &member, const Address &address)
    {
        return std::ranges::any_of(member.named, [&address](const Address &one) { return same(one, address); });
    }

    // The address of an ip for the socket of gossip, none when it can't reach that family
    std::optional<Address> reachable(const std::string &ip, uint16_t port, bool v6)
    {
        if (ip.contains(':'))
        {
            return v6 ? std::optional(Address(ip, port)) : std::nullopt;
        }

        return Address(v6 ? "::ffff:" + ip : ip, port);
    }

    std::string mac(const State &state, std::string_view body, const std::string &key)
    {
        std::string signed_part = state.network + std::string(body);
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned int size = 0;

        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), reinterpret_cast<const unsigned char *>(signed_part.data()),
             signed_part.size(), out, &size);

        return std::string(reinterpret_cast<char *>(out), kMacSize);
    }

    // The format for one member: the second one is signed with the key of this server, a member that said it reads only the first one gets that
    // A member that never said gets the second one, a build from before it speaks the first one and says so, then it gets that back
    int format_for(const State &state, const std::string &target)
    {
        auto member = state.members.find(target);

        if (!state.signs || (member != state.members.end() && member->second.newest == 1))
        {
            return 1;
        }

        return std::min(2, ansekai::network::protocol::kNewest);
    }

    // Does a member surely have the certificate of this server, it opens packets without it then
    bool holds_ours(const State &state, const std::string &target)
    {
        auto member = state.members.find(target);

        return member != state.members.end() && !state.certificate.empty() && member->second.holds == state.certificate;
    }

    // Every packet tells who sent it and its own state first, news fills the rest of the room
    // The certificate of this server takes half a packet: it goes along unless the target surely has it and there is news in its place.
    // True when it went along
    bool send(State &state, uint16_t port, const Address &to, json message, const std::string &target, bool news)
    {
        auto member = state.members.find(target);
        bool full = !holds_ours(state, target) || (news && state.broadcasts.empty() && message["t"] == "ping");
        Update self = self_update(state, port);

        self.certificate = full ? self.certificate : "";

        json updates = json::array({update_json(self)});

        // A member we think is down hears it, so it can say it isn't
        if (member != state.members.end() && member->second.status != Status::Alive)
        {
            Update down{target, member->second.role, member->second.region, member->second.port, member->second.status, member->second.incarnation};

            // It may not remember a number like this, its own signature on it tells that it said it
            down.stamp = far_ahead(down.incarnation) ? member->second.stamp : "";
            updates.push_back(update_json(down));
        }

        message["f"] = state.name;
        message["ts"] = now_ms();

        int format = format_for(state, target);
        auto packed = [&] { return message.dump().size() + updates.dump().size() + kMacSize + 8 + (format >= 2 ? kSignatureSize : 0); };
        std::size_t size = packed();

        // As many names to ask for as fit, news of the others comes again
        while (size > kMaxPacket && message["t"] == "who" && message["x"].size() > 1)
        {
            message["x"].erase(message["x"].size() - 1);
            size = packed();
        }

        // Two certificates may not fit. Who asks for one heard of the member in a packet of this server that it could open, so it has the one of this server
        if (size > kMaxPacket && message["t"] == "told" && !self.certificate.empty())
        {
            self.certificate.clear();
            updates.front() = update_json(self);
            size = packed();
        }

        if (news)
        {
            // The packet as it is for a member that has the certificate of this server
            std::size_t bare = size - self.certificate.size();

            std::ranges::sort(state.broadcasts, {}, &Broadcast::sent);

            for (auto &broadcast : state.broadcasts)
            {
                json value = update_json(broadcast.update);
                std::size_t extra = value.dump().size() + 1;

                // With long names a certificate fits in no packet at all, who doesn't know the member asks for it
                if (bare + extra > kMaxPacket)
                {
                    value.erase("c");
                    extra = value.dump().size() + 1;
                }

                // One that doesn't fit now waits for a packet with more room and doesn't hold back the ones behind it
                if (size + extra > kMaxPacket)
                {
                    continue;
                }

                size += extra;
                updates.push_back(std::move(value));
                broadcast.sent++;
            }

            // A fact is told a few times more than the log of the size, by then nearly everyone heard it
            std::size_t limit = 3;

            for (std::size_t count = state.members.size() + 1; count > 1; count /= 2)
            {
                limit += 2;
            }

            std::erase_if(state.broadcasts, [limit](const Broadcast &broadcast) { return broadcast.sent >= limit; });
        }

        message["u"] = std::move(updates);

        // The first byte tells the format, it is signed with the rest so nobody on the way can lower it
        // The key of gossip keeps strangers out, the signature of the second format tells which member sent it: every member knows the key of gossip
        std::string head(1, static_cast<char>(format));
        std::string body = message.dump();
        std::string signature = format >= 2 ? ansekai::auth::sign(state.private_key, state.network + head + body) : "";
        auto packet = std::make_shared<std::string>(head + mac(state, head + signature + body, state.key) + signature + body);

        state.socket.send_to(*packet, to, [packet](tsunagi::net::udp::SendResult) {});

        return full;
    }

    // The whole list, split into packets that fit
    void send_all(State &state, uint16_t port, const Address &to, const std::string &target, const char *type)
    {
        std::vector<json> updates;

        for (const auto &[name, member] : state.members)
        {
            Update update{name, member.role, member.region, member.port, member.status, member.incarnation};

            update.stamp = member.status == Status::Alive || far_ahead(member.incarnation) ? member.stamp : "";
            updates.push_back(update_json(update));
        }

        // What every part starts with: the head of the packet, the message without its list and this server itself
        Update self = self_update(state, port);

        self.certificate = holds_ours(state, target) ? "" : self.certificate;

        std::size_t first = 300 + state.name.size() + target.size() + update_json(self).dump().size();
        std::size_t index = 0;

        do
        {
            json part = json::array();
            std::size_t size = first;

            for (; index < updates.size() && (part.empty() || size + updates[index].dump().size() < kMaxPacket); index++)
            {
                size += updates[index].dump().size() + 1;
                part.push_back(updates[index]);
            }

            json message = {{"t", type}, {"x", part}};

            send(state, port, to, std::move(message), target, false);
        } while (index < updates.size());
    }

    // A member that heard a name it doesn't know gets the certificate of it, each in a packet of its own
    void send_told(State &state, uint16_t port, const Address &to, const std::string &target, const json &names)
    {
        std::size_t told = 0;

        for (const auto &name : names)
        {
            auto member = name.is_string() ? state.members.find(name.get<std::string>()) : state.members.end();

            if (told < kMaxAsked && member != state.members.end() && member->second.status == Status::Alive && !member->second.certificate.empty())
            {
                const Member &known = member->second;
                Update update{member->first, known.role, known.region, known.port, known.status, known.incarnation, known.certificate};

                update.stamp = known.stamp;
                send(state, port, to, {{"t", "told"}, {"x", json::array({update_json(update)})}}, target, false);
                told++;
            }
        }
    }

    void publish(const State &state)
    {
        std::map<std::string, Health> health;

        for (const auto &[name, member] : state.members)
        {
            health[name] = {status_text(member.status), member.last_seen, member.software, member.oldest, member.newest, member.peer, member.update, member.rooms, member.key};
        }

        auto updating = ansekai::network::updating::state();

        health[state.name] = {"alive", now_ms(), ansekai::network::protocol::software(), ansekai::network::protocol::kOldest,
                              ansekai::network::protocol::kNewest, state.peer, updating.active ? updating.deadline : 0, updating.rooms};

        std::scoped_lock lock(shared_mutex);

        published = std::move(health);
    }

    std::string key_in(const std::string &certificate);

    void persist(State &state, const Update &update)
    {
        state.worker.push([update]
        {
            auto &database = ansekai::db::thread_connection();
            std::string key = key_in(update.certificate);
            ansekai::db::Transaction transaction(database);

            // A member taken out while this waited stays out, and the name of one that was forgotten stays free
            // One that joined has its row with what was said about new games. One without a row, after an older copy of the database was put back, gets none
            // until the admin says so
            database.query("INSERT INTO network_members (name, role, gossip_port, status, region, certificate, takes_games) "
                           "SELECT $1, $2, $3::int, $4, $5, $6, false WHERE NOT EXISTS (SELECT 1 FROM network_removed WHERE name = $1) "
                           "AND NOT EXISTS (SELECT 1 FROM network_forgotten WHERE member_key = $7) "
                           "ON CONFLICT (name) DO UPDATE SET role = $2, status = $4, last_seen = now(), "
                           "region = CASE WHEN $5 = '' THEN network_members.region ELSE $5 END, "
                           "certificate = CASE WHEN $6 = '' THEN network_members.certificate ELSE $6 END, "
                           "gossip_port = CASE WHEN $3::int = 0 THEN network_members.gossip_port ELSE $3::int END",
                           {update.name, update.role, std::to_string(update.port), status_text(update.status), update.region, update.certificate, key});

            // The statement above may have waited for the one that took the row away, and put it back without seeing why it went
            database.query("DELETE FROM network_members WHERE name = $1 AND (EXISTS (SELECT 1 FROM network_removed WHERE name = $1) "
                           "OR (certificate = $2 AND EXISTS (SELECT 1 FROM network_forgotten WHERE member_key = $3)))",
                           {update.name, update.certificate, key});
            transaction.commit();
        });
    }

    // The number this server says it is alive with stays known over a restart
    void write_incarnation(State &state)
    {
        state.worker.push([incarnation = state.incarnation]
        {
            ansekai::db::thread_connection().query("UPDATE site_settings SET gossip_incarnation = GREATEST(gossip_incarnation, $1::bigint)", {std::to_string(incarnation)});
        });
    }

    void suspect(State &state, const std::string &name);

    // Ask an address whether a member is there, and the one in use with it. What a name server says and where a packet came from are only hints:
    // the first may be wrong for a while, and a packet that somebody saw on its way can be sent again from anywhere. Who answers a ping has the key of the member
    void try_address(State &state, const std::string &name, const Address &address)
    {
        Member &member = state.members.at(name);
        auto ask = [&state, &name, &member](const Address &to)
        {
            uint64_t seq = ++state.seq;

            member.tries.push_back({to, seq});
            send(state, state.port, to, {{"t", "ping"}, {"q", seq}}, name, false);
        };

        if (member.tries.size() >= kMaxTries || std::ranges::any_of(member.tries, [&address](const Try &one) { return same(one.address, address); }))
        {
            return;
        }

        if (member.tries.empty())
        {
            member.tried = Clock::now();

            if (member.address && !same(*member.address, address))
            {
                ask(*member.address);
            }
        }

        ask(address);
    }

    // A member answered a ping where the ping went, signed, and that is where it is. Written down now and then: the firewall and the next start of this
    // server read it
    void note_answer(State &state, const std::string &name, Member &member, const Address &from)
    {
        std::string ip = ansekai::network::plain_ip(from.ip());
        int64_t now = now_ms() / 1000;

        if (auto known = member.answered.find(ip); known != member.answered.end() && now - known->second < kWriteAnswered && now >= known->second)
        {
            return;
        }

        member.answered[ip] = now;
        ansekai::network::trim_answered(member.answered, now);
        state.worker.push([name, text = ansekai::network::answered_text(member.answered, state.key)]
        {
            ansekai::db::thread_connection().query("UPDATE network_members SET addresses = $1::jsonb WHERE name = $2", {text, name});
        });
    }

    // Pick among the addresses that answered: the one the name leads to, then the one in use. Another one takes over only when neither says a word,
    // so a member that passes the packets of another one on doesn't become its address
    void settle(State &state, const std::string &name, Member &member)
    {
        if (member.tries.empty() || Clock::now() - member.tried < kTryTime)
        {
            return;
        }

        auto rank = [&member](const Try &one)
        {
            return !one.answered ? 0 : is_named(member, one.address) ? 3 : member.address && same(*member.address, one.address) ? 2 : 1;
        };
        auto best = std::ranges::max_element(member.tries, {}, rank);

        if (rank(*best) > 0)
        {
            if (!member.address || !same(*member.address, best->address))
            {
                std::cerr << "gossip: " << name << " answers at " << best->address.ip() << ", it was " << (member.address ? member.address->ip() : "nowhere") << std::endl;
                member.address = best->address;
            }

            note_answer(state, name, member, best->address);
        }

        member.tries.clear();
    }

    void look_up(const State &state, const std::string &name, Member &member)
    {
        member.looked = Clock::now();
        member.lookup = sockets::lookup(host_of(name), member.port, SOCK_DGRAM, state.v6 ? AF_INET6 : AF_INET);
    }

    // A member we only know by name gets its address from the name server
    void learn_address(State &state, const std::string &name)
    {
        Member &member = state.members.at(name);

        if (member.address || member.lookup)
        {
            return;
        }

        // Without a gossip port it can't be pinged either, it isn't taken as alive on its word alone
        if (member.port == 0)
        {
            suspect(state, name);
        }
        else if (Clock::now() - member.looked >= kLookAgain)
        {
            look_up(state, name, member);
        }
    }

    // The answer of the name server for a member, nothing when there was none
    void take_lookup(State &state, const std::string &name, const sockets::Found &found)
    {
        Member &member = state.members.at(name);
        bool silent = Clock::now() - member.heard >= kSilent;

        if (found)
        {
            member.named.clear();

            for (const sockets::Address &address : *found | std::views::take(kMaxNamed))
            {
                member.named.emplace_back(Address(reinterpret_cast<const sockaddr *>(&address.value), address.size).ip(), member.port);
            }
        }

        std::vector<Address> others = member.named;

        // While it says nothing it may also be where it answered before: its name leads somewhere else for a while when a page stands in front of it
        if (silent || !member.address)
        {
            for (const auto &[ip, at] : member.answered)
            {
                if (auto address = reachable(ip, member.port, state.v6))
                {
                    others.push_back(*address);
                }
            }
        }

        if (!member.address && !others.empty())
        {
            member.address = others.front();
        }

        // A name that leads nowhere can't be pinged, it would stay alive for ever; a member that lives says so itself
        if (!member.address)
        {
            suspect(state, name);
            return;
        }

        if (std::exchange(member.greet, false))
        {
            send_all(state, state.port, *member.address, name, "sync");
        }

        if (silent || !is_named(member, *member.address))
        {
            for (const Address &address : others)
            {
                try_address(state, name, address);
            }
        }
    }

    // Once a round: what the name servers said, which address of a member it is, and the next name. A member that lives says so from where it is, but
    // its packets may not come in before this server wrote to it, a firewall on the way only lets answers through
    void find_members(State &state)
    {
        auto now = Clock::now();
        std::pair<const std::string, Member> *due = nullptr;

        for (auto &entry : state.members)
        {
            auto &[name, member] = entry;

            settle(state, name, member);

            if (member.lookup)
            {
                bool ready = member.lookup->wait_for(std::chrono::seconds(0)) == std::future_status::ready;

                if (ready || now - member.looked >= kLookupTimeout)
                {
                    auto found = ready ? member.lookup->get() : std::nullopt;

                    member.lookup.reset();
                    take_lookup(state, name, found);
                }
            }
            else if (member.port != 0 && now - member.looked >= (!member.address || now - member.heard >= kSilent ? std::chrono::seconds(kLookAgain) : std::chrono::seconds(kLookAtAll)) &&
                     (due == nullptr || member.looked < due->second.looked))
            {
                due = &entry;
            }
        }

        // One a round is enough for a member that moved, and a network where many are down asks no more than that
        if (due != nullptr)
        {
            look_up(state, due->first, due->second);
        }
    }

    // A member that is out keeps no place: an address it had isn't the one of another member, unless the name of that one leads there
    void take_away(State &state, const std::string &name)
    {
        auto gone = state.members.find(name);

        if (gone != state.members.end())
        {
            std::set<std::string> its;

            for (const auto &[ip, at] : gone->second.answered)
            {
                its.insert(ip);
            }

            if (gone->second.address)
            {
                its.insert(ansekai::network::plain_ip(gone->second.address->ip()));
            }

            state.members.erase(gone);

            for (auto &[other, member] : state.members)
            {
                if (member.address && its.contains(ansekai::network::plain_ip(member.address->ip())) && !is_named(member, *member.address))
                {
                    member.address.reset();
                    member.looked = kNever;
                }
            }
        }

        std::erase_if(state.broadcasts, [&name](const Broadcast &broadcast) { return broadcast.update.name == name; });
        publish(state);
    }

    void tell(State &state, const Update &update)
    {
        std::erase_if(state.broadcasts, [&update](const Broadcast &broadcast) { return broadcast.update.name == update.name; });
        state.broadcasts.push_back({update});
    }

    bool certified(const State &state, const Update &update)
    {
        return ansekai::network::certified(ansekai::core::parse_json(update.certificate), update.name, update.role, update.region, state.public_key);
    }

    std::string key_in(const std::string &certificate)
    {
        return ansekai::network::certificate_key(ansekai::core::parse_json(certificate));
    }

    // A certificate replaces the one known only when the main signed it later, and one with a key is never replaced by one without:
    // an old certificate of a member is still signed, with it someone could speak for that member as if it had no key
    bool newer_certificate(const std::string &current, const std::string &offered)
    {
        json known = ansekai::core::parse_json(current);
        json next = ansekai::core::parse_json(offered);

        if (!known.is_object() || !known.contains("issued") || !known["issued"].is_number_integer())
        {
            return true;
        }

        return next.is_object() && next.contains("issued") && next["issued"].is_number_integer() && next["issued"].get<int64_t>() >= known["issued"].get<int64_t>() &&
               (ansekai::network::certificate_key(known).empty() || !ansekai::network::certificate_key(next).empty());
    }

    void set_certificate(Member &member, const std::string &certificate)
    {
        member.certificate = certificate;
        member.key = key_in(certificate);
    }

    // Did the member itself sign that it is alive at this incarnation and port, nobody else can raise its incarnation
    bool stamped(const State &state, const std::string &key, const Update &update)
    {
        return !update.stamp.empty() && ansekai::auth::verify_signature(key, stamp_text(state, update.name, update.incarnation, update.port), update.stamp);
    }

    // Take a fact if it is newer than what we know, then pass it on
    // The reporter is the member that sent it, empty when this server saw it itself
    void apply(State &state, const Update &update, const std::string &reporter = "")
    {
        if (state.removed.contains(update.name))
        {
            return;
        }

        if (update.name == state.name)
        {
            // Someone thinks this server is down, a higher incarnation says it isn't. Every packet of this server starts with it
            // The others may know a higher one than it has now, from when its clock was ahead. Far above the clock it is made up,
            // the highest number would wrap it around to nothing: only the one it has and one it signed itself are believed there
            if (update.status != Status::Alive && update.incarnation >= state.incarnation &&
                (!far_ahead(update.incarnation) || update.incarnation == state.incarnation ||
                 (state.signs && update.incarnation < kHighest && stamped(state, key_in(state.certificate), update))))
            {
                state.incarnation = update.incarnation + 1;
                write_incarnation(state);
            }

            return;
        }

        auto known = state.members.find(update.name);

        // A member nobody told about is only taken with a certificate of the main, a member that knows the key of gossip can't make one up
        // Its role and region can't change without a new certificate either
        if (known == state.members.end() ? !certified(state, update)
                                         : (update.role != known->second.role || (!update.region.empty() && update.region != known->second.region)) && !certified(state, update))
        {
            return;
        }

        // What signs for the member: a newer certificate in the news may carry a new key
        bool offered = !update.certificate.empty() && certified(state, update) &&
                       (known == state.members.end() || newer_certificate(known->second.certificate, update.certificate));
        std::string key = offered ? key_in(update.certificate) : known != state.members.end() ? known->second.key : "";

        if (!reporter.empty())
        {
            // A member that isn't known yet comes in alive, from itself or with its stamp, nobody brings in a member that is down
            if (known == state.members.end() && update.status != Status::Alive)
            {
                return;
            }

            // A member with a key says itself that it is alive, others only pass on what it signed
            if (!key.empty() && update.status == Status::Alive && !stamped(state, key, update))
            {
                return;
            }

            // Down at an incarnation the member never said is made up, it would hold it down for good
            if (known != state.members.end() && !known->second.key.empty() && update.status != Status::Alive && update.incarnation > known->second.incarnation)
            {
                return;
            }
        }

        // One member alone can't take another down, the others need to hear it from a second one or see it themselves
        if (known != state.members.end() && !reporter.empty() && update.status != Status::Alive)
        {
            auto now = Clock::now();
            auto &accusers = known->second.accusers;

            accusers[reporter] = now;
            std::erase_if(accusers, [now](const auto &accuser) { return now - accuser.second > kAccusationWindow; });

            if (accusers.size() < kAccusers)
            {
                return;
            }
        }

        auto [found, added] = state.members.try_emplace(update.name);
        Member &member = found->second;

        bool renewed = !update.certificate.empty() && (added || offered) && member.certificate != update.certificate;

        if (renewed)
        {
            set_certificate(member, update.certificate);
        }

        // Only the member itself tells its build, a newer word of it replaces an older one even when nothing else changed
        if (update.newest != 0 && (reporter.empty() || reporter == update.name) && (added || update.incarnation >= member.incarnation))
        {
            member.software = update.software;
            member.oldest = update.oldest;
            member.newest = update.newest;
            member.peer = update.peer;
            member.update = update.update;
            member.rooms = update.rooms;
        }

        if (!added)
        {
            bool newer = update.status == Status::Alive     ? update.incarnation > member.incarnation
                         : update.status == Status::Suspect ? (member.status == Status::Alive && update.incarnation >= member.incarnation) ||
                                                                  (member.status == Status::Suspect && update.incarnation > member.incarnation)
                                                            : member.status != Status::Dead && update.incarnation >= member.incarnation;

            if (!newer)
            {
                // Its new key would be gone after a restart, and its packets opened with the old one
                if (renewed)
                {
                    persist(state, {update.name, member.role, member.region, member.port, member.status, member.incarnation, member.certificate});
                }

                return;
            }
        }

        bool turned = added || member.status != update.status;
        bool changed = turned || renewed;

        if (update.status == Status::Suspect && member.status != Status::Suspect)
        {
            member.suspect_since = Clock::now();
        }

        if (update.port != 0 && update.port != member.port)
        {
            member.port = update.port;
            member.address.reset();
            member.looked = kNever;
        }

        // Every change of a member goes in the log: a member that comes and goes shows when, and who said so
        if (!added && member.status != update.status)
        {
            std::cerr << "gossip: " << update.name << " is " << status_text(update.status) << ", it was " << status_text(member.status) << std::endl;
        }

        member.role = update.role;
        member.status = update.status;

        if (!update.region.empty())
        {
            changed = changed || member.region != update.region;
            member.region = update.region;
        }
        member.incarnation = update.incarnation;

        if (update.status == Status::Alive)
        {
            member.accusers.clear();
            member.stamp = update.stamp;
        }

        // The certificate goes along while it is new, the others have it or ask for it
        Update news{update.name, update.role, member.region, member.port, update.status, update.incarnation, renewed ? member.certificate : ""};

        news.stamp = update.status == Status::Alive ? member.stamp : "";
        tell(state, news);

        if (changed)
        {
            persist(state, {update.name, update.role, member.region, member.port, update.status, update.incarnation, member.certificate});
        }

        learn_address(state, update.name);

        // The end of the round is up to a second away, a member that was in doubt for a moment would count as down until then
        if (turned)
        {
            publish(state);
        }
    }

    void suspect(State &state, const std::string &name)
    {
        auto member = state.members.find(name);

        if (member != state.members.end() && member->second.status == Status::Alive)
        {
            std::cerr << "gossip: no answer from " << name << ", not even through other members" << std::endl;
            apply(state, {name, member->second.role, member->second.region, member->second.port, Status::Suspect, member->second.incarnation});
        }
    }

    // What the database remembers, on the worker: the incarnation, this server takes part from then on, and the members with where they answered before.
    // Their names are looked up then, the whole list is traded with each of them
    void remember(State &state, const std::string &name)
    {
        auto &database = ansekai::db::thread_connection();

        // Higher after every restart, news from before it is older. The clock alone doesn't promise that, it may have been ahead the last time
        auto kept = database.query("UPDATE site_settings SET gossip_incarnation = GREATEST($1::bigint, gossip_incarnation + $2::bigint) RETURNING gossip_incarnation",
                                   {std::to_string(now_ms()), std::to_string(kUnwritten)});
        auto rows = database.query("SELECT name, role, gossip_port, status, region, certificate, addresses::text FROM network_members WHERE name <> $1", {name});
        std::set<std::string> removed;

        for (const auto &row : database.query("SELECT name FROM network_removed"))
        {
            removed.insert(*row[0]);
        }

        std::vector<std::pair<Update, std::string>> remembered;

        for (const auto &row : rows)
        {
            remembered.emplace_back(Update{*row[0], *row[1], *row[4], static_cast<uint16_t>(std::stoi(*row[2])), parse_status(*row[3]).value_or(Status::Alive), 0, *row[5]}, *row[6]);
        }

        state.loop.post([&state, remembered, removed = std::move(removed), incarnation = std::stoull(*kept.front()[0])]
        {
            state.removed.insert(removed.begin(), removed.end());
            state.incarnation = std::max(state.incarnation, static_cast<uint64_t>(incarnation));
            state.ready = true;

            for (const Update &update : std::exchange(state.admitted, {}))
            {
                apply(state, update);
            }

            // All names at once, a name server that doesn't answer holds this up only once
            for (const auto &[update, addresses] : remembered)
            {
                auto [found, added] = state.members.try_emplace(update.name);
                Member &member = found->second;

                if (added)
                {
                    member.role = update.role;
                    member.region = update.region;
                    member.port = update.port;

                    // Nobody knows since when it was in doubt, it gets the time to answer that any other has
                    member.status = update.status == Status::Suspect ? Status::Alive : update.status;
                    member.answered = ansekai::network::answered_from(addresses, state.key, now_ms() / 1000);
                    member.greet = true;
                    set_certificate(member, update.certificate);

                    if (member.port != 0)
                    {
                        look_up(state, update.name, member);
                    }
                }
            }

            publish(state);
        });
    }

    // Take part once this server has a network
    void start(State &state)
    {
        auto settings = ansekai::site::settings();

        if (!settings->setup_done || settings->network_id.empty() || settings->gossip_key.empty() || settings->node_name.empty())
        {
            return;
        }

        if (state.starting)
        {
            return;
        }

        state.starting = true;
        state.name = settings->node_name;
        state.role = settings->role;
        state.network = settings->network_id;
        state.key = settings->gossip_key;
        state.region = settings->region;
        state.certificate = settings->certificate;
        state.public_key = settings->ticket_public;
        state.private_key = settings->member_private;
        state.signs = !state.private_key.empty() && key_in(state.certificate) == settings->member_public;

        state.worker.push([&state, name = state.name]
        {
            try
            {
                remember(state, name);
            }
            catch (const std::exception &)
            {
                // The database didn't answer, the next round asks again
                state.loop.post([&state] { state.starting = false; });
                throw;
            }
        });
    }

    std::optional<std::string> pick(State &state)
    {
        auto has_address = [](const Member &member) { return member.address.has_value(); };

        if (++state.rounds % kDeadProbeEvery == 0)
        {
            std::vector<std::string> dead;

            for (const auto &[name, member] : state.members)
            {
                if (member.status == Status::Dead && has_address(member))
                {
                    dead.push_back(name);
                }
            }

            if (!dead.empty())
            {
                return dead[std::uniform_int_distribution<std::size_t>(0, dead.size() - 1)(state.random)];
            }
        }

        for (std::size_t tries = 0; tries < 2; tries++)
        {
            while (state.next < state.order.size())
            {
                const std::string &name = state.order[state.next++];
                auto member = state.members.find(name);

                if (member != state.members.end() && member->second.status != Status::Dead && has_address(member->second))
                {
                    return name;
                }
            }

            state.order.clear();
            state.next = 0;

            for (auto &[name, member] : state.members)
            {
                if (!has_address(member))
                {
                    learn_address(state, name);
                }

                state.order.push_back(name);
            }

            std::ranges::shuffle(state.order, state.random);
        }

        return std::nullopt;
    }

    void round(State &state, uint16_t port)
    {
        if (!state.ready)
        {
            start(state);
            return;
        }

        // The admin renamed the region of this server, a higher incarnation makes everyone take the news
        // A new name only happens while there is nobody to tell
        auto settings = ansekai::site::settings();

        // A certificate with the key of this server came from the main: from now on it signs, the others take its key with the news
        if (settings->region != state.region || settings->node_name != state.name || settings->certificate != state.certificate)
        {
            state.region = settings->region;
            state.name = settings->node_name;
            state.certificate = settings->certificate;
            state.private_key = settings->member_private;
            state.signs = !state.private_key.empty() && key_in(state.certificate) == settings->member_public;
            state.incarnation++;
            write_incarnation(state);
        }

        // The main took a member out and gave the rest a new key
        if (settings->gossip_key != state.key)
        {
            state.previous_key = state.key;
            state.previous_until = Clock::now() + kOldKeyFor;
            state.key = settings->gossip_key;

            // Who answered under the old key may have been helped by the server that is out now: every member shows again where it is
            for (auto &[name, member] : state.members)
            {
                member.answered.clear();
                member.looked = kNever;
            }
        }

        state.public_key = settings->ticket_public;

        auto now = Clock::now();

        // Every packet starts with this server itself, news about it needs no room of its own

        // Nobody reached the last one, not even through others
        if (state.probe && !state.acked)
        {
            suspect(state, state.probe->first);
        }

        state.probe.reset();

        std::vector<Update> deaths;

        for (const auto &[name, member] : state.members)
        {
            if (member.status == Status::Suspect && now - member.suspect_since >= kSuspectTimeout)
            {
                deaths.push_back({name, member.role, member.region, member.port, Status::Dead, member.incarnation});
            }
        }

        for (const auto &update : deaths)
        {
            apply(state, update);
        }

        std::erase_if(state.relays, [now](const auto &relay) { return now - relay.second.started > kProbePeriod; });
        find_members(state);

        if (auto target = pick(state))
        {
            uint64_t seq = ++state.seq;

            state.probe = {*target, seq};
            state.acked = false;
            state.probed_at = *state.members.at(*target).address;
            state.probed_with = send(state, port, state.probed_at, {{"t", "ping"}, {"q", seq}}, *target, true) ? state.certificate : "";

            // No answer soon, a few others try, the target may only be cut off from this server
            state.indirect.after(kAckTimeout, [&state, port, target = *target, seq]
            {
                if (!state.probe || state.probe->second != seq || state.acked)
                {
                    return;
                }

                // It may have lost what it knew of this server, then it opens no packet without the certificate
                if (auto member = state.members.find(target); member != state.members.end())
                {
                    member->second.holds.clear();
                }

                std::vector<std::string> helpers;

                for (const auto &[name, member] : state.members)
                {
                    if (name != target && member.status == Status::Alive && member.address)
                    {
                        helpers.push_back(name);
                    }
                }

                std::ranges::shuffle(helpers, state.random);
                helpers.resize(std::min(helpers.size(), kIndirectProbes));

                for (const auto &helper : helpers)
                {
                    send(state, port, *state.members.at(helper).address, {{"t", "req"}, {"q", seq}, {"x", target}}, helper, true);
                }
            });
        }

        publish(state);
    }

    // The key that signed a packet: the one this server knows for its sender, or a newer one the certificate of the sender in the packet carries
    std::string sender_key(const State &state, const std::string &from, const json &message)
    {
        auto known = state.members.find(from);
        std::string certificate = known != state.members.end() ? known->second.certificate : "";

        if (message.contains("u") && message["u"].is_array() && !message["u"].empty())
        {
            auto self = parse_update(message["u"][0]);

            if (self && self->name == from && !self->certificate.empty() && certified(state, *self) && newer_certificate(certificate, self->certificate))
            {
                return key_in(self->certificate);
            }
        }

        return known != state.members.end() ? known->second.key : "";
    }

    void receive(State &state, uint16_t port, const tsunagi::net::udp::Datagram &packet)
    {
        std::string_view data = packet.data.data();

        if (!state.ready || packet.truncated || data.size() <= kMacSize + 1)
        {
            return;
        }

        // A format this build doesn't read is left alone, the sender waits for this server to catch up and sends an older one
        auto format = static_cast<unsigned char>(data[0]);

        if (!ansekai::network::protocol::readable(format))
        {
            return;
        }

        std::size_t signature_size = format >= 2 ? kSignatureSize : 0;

        if (data.size() <= 1 + kMacSize + signature_size)
        {
            return;
        }

        std::string_view signature = data.substr(1 + kMacSize, signature_size);
        std::string_view body = data.substr(1 + kMacSize + signature_size);
        std::string signed_part = std::string(data.substr(0, 1)) + std::string(signature) + std::string(body);
        auto opens = [&](const std::string &key) { return !key.empty() && CRYPTO_memcmp(mac(state, signed_part, key).data(), data.data() + 1, kMacSize) == 0; };
        auto now = Clock::now();

        // Packets that were on their way when the key changed still count for a short while
        if (!opens(state.key) && !(now < state.previous_until && opens(state.previous_key)))
        {
            return;
        }

        // The same packet twice is a replay, a member never sends one packet twice
        std::string tag(data.substr(0, 1 + kMacSize));

        while (!state.seen_order.empty() && (now - state.seen_order.front().first > std::chrono::milliseconds(kMaxSkew) * 2 || state.seen_order.size() > kMaxSeen))
        {
            state.seen.erase(state.seen_order.front().second);
            state.seen_order.pop_front();
        }

        if (!state.seen.insert(tag).second)
        {
            return;
        }

        state.seen_order.emplace_back(now, tag);

        json message = ansekai::core::parse_json(body);

        if (!message.is_object() || !message.contains("t") || !message["t"].is_string() || !message.contains("f") || !message["f"].is_string() ||
            !message.contains("ts") || !message["ts"].is_number_integer() || message["ts"].get<int64_t>() < now_ms() - kMaxSkew || message["ts"].get<int64_t>() > now_ms() + kMaxSkew)
        {
            return;
        }

        std::string type = message["t"].get<std::string>();
        std::string from = message["f"].get<std::string>();
        uint64_t seq = message.contains("q") && message["q"].is_number_unsigned() ? message["q"].get<uint64_t>() : 0;

        // Every member knows the key of gossip, so the sender is who signed: a member with a key signs every packet with it,
        // the first format without a signature is only taken from a member that has none yet, a build from before member keys
        std::string key = sender_key(state, from, message);

        // A name nobody knows has no key either: in the first format it would be a new accuser for every name a member makes up,
        // and only this server speaks for itself
        if (from == state.name || (format < 2 && !state.members.contains(from)))
        {
            return;
        }

        if (format >= 2 ? key.empty() || !ansekai::auth::verify_signature(key, state.network + std::string(data.substr(0, 1)) + std::string(body), signature) : !key.empty())
        {
            return;
        }

        json unknown = json::array();

        for (const char *field : {"u", "x"})
        {
            if (message.contains(field) && message[field].is_array())
            {
                for (const auto &value : message[field])
                {
                    if (auto update = parse_update(value))
                    {
                        apply(state, *update, from);

                        // Most news comes without the certificate of its member, one this server never heard of can't be taken like that
                        if (update->certificate.empty() && update->status == Status::Alive && update->name != state.name && !state.members.contains(update->name) &&
                            !state.removed.contains(update->name) && unknown.size() < kMaxAsked)
                        {
                            unknown.push_back(update->name);
                        }
                    }
                }
            }
        }

        if (!unknown.empty())
        {
            send(state, port, packet.from, {{"t", "who"}, {"x", unknown}}, from, false);
        }

        // Where its packet came from is where it is when nothing better is known, any other place has to answer first
        if (auto sender = state.members.find(from); sender != state.members.end())
        {
            Member &member = sender->second;

            member.heard = now;
            member.last_seen = now_ms();

            if (!member.address)
            {
                member.address = packet.from;
            }
            else if (!same(*member.address, packet.from))
            {
                try_address(state, from, packet.from);
            }
        }

        if (type == "ping")
        {
            send(state, port, packet.from, {{"t", "ack"}, {"q", seq}}, from, true);
        }
        else if (type == "ack")
        {
            auto member = state.members.find(from);

            // From the address that was asked, under its own number: the same packet sent on by somebody else is no answer
            if (member != state.members.end())
            {
                for (Try &one : member->second.tries)
                {
                    one.answered = one.answered || (one.seq == seq && same(one.address, packet.from));
                }
            }

            if (state.probe && state.probe->second == seq)
            {
                state.acked = true;

                if (from == state.probe->first && member != state.members.end())
                {
                    if (same(state.probed_at, packet.from))
                    {
                        note_answer(state, from, member->second, packet.from);
                    }

                    // Its own answer to a ping with the certificate: it has it now
                    if (!state.probed_with.empty())
                    {
                        member->second.holds = state.probed_with;
                    }
                }
            }
            else if (auto relay = state.relays.find(seq); relay != state.relays.end())
            {
                send(state, port, relay->second.requester, {{"t", "ack"}, {"q", relay->second.seq}}, relay->second.name, true);
                state.relays.erase(relay);
            }
        }
        else if (type == "req" && message.contains("x") && message["x"].is_string())
        {
            auto target = state.members.find(message["x"].get<std::string>());

            if (target != state.members.end() && target->second.address)
            {
                uint64_t own = ++state.seq;

                state.relays[own] = {packet.from, from, seq, Clock::now()};
                send(state, port, *target->second.address, {{"t", "ping"}, {"q", own}}, target->first, true);
            }
        }
        else if (type == "who" && message.contains("x") && message["x"].is_array())
        {
            send_told(state, port, packet.from, from, message["x"]);
        }
        else if (type == "sync")
        {
            // A member trades its list when it starts, it may know less than before
            if (auto member = state.members.find(from); member != state.members.end())
            {
                member->second.holds.clear();
            }

            send_all(state, port, packet.from, from, "synced");
        }
    }
} // namespace

/**
 * Watch the members on the current thread
 */
void ansekai::network::gossip::run(const Config &config)
{
    tsunagi::Loop loop({.entries = kEntries, .buffer_count = kBufferCount, .buffer_size = kBufferSize});
    auto socket = UdpSocket::bind(loop, config.gossip_address, config.gossip_port);
    tsunagi::Timer indirect(loop);
    tsunagi::Timer probes(loop);
    tsunagi::Timer syncs(loop);
    Worker worker;
    State state{.loop = loop, .socket = socket, .indirect = indirect, .worker = worker, .v6 = config.gossip_address.contains(':')};

    state.peer = config.peer_port;
    state.port = config.gossip_port;
    state.seq = state.random() >> 2;
    uint16_t port = config.gossip_port;

    Clock::time_point told; // Outside of the callback, the socket calls copies of it

    socket.on_recv([&state, port, &told](tsunagi::net::udp::RecvResult packet)
    {
        // The socket receives again a moment later. An error that stays is told now and then
        if (!packet)
        {
            if (packet.error() != std::errc::operation_canceled && Clock::now() - told > kTellErrors)
            {
                told = Clock::now();
                std::cerr << "gossip: a packet didn't come in, " << packet.error().message() << std::endl;
            }

            return;
        }

        // Whatever a packet holds, it is one packet that is lost and never gossip itself: without it this server sees nobody die
        try
        {
            receive(state, port, *packet);
        }
        catch (const std::exception &error)
        {
            std::cerr << "gossip: a packet that can't be read, " << error.what() << std::endl;
        }
    });

    probes.every(kProbePeriod, [&state, port] { round(state, port); });

    // Trading the whole list now and then heals what a lost packet or a long split left behind
    syncs.every(kSyncPeriod, [&state, port]
    {
        std::vector<std::pair<std::string, Address>> alive;

        for (const auto &[name, member] : state.members)
        {
            if (member.status == Status::Alive && member.address)
            {
                alive.emplace_back(name, *member.address);
            }
        }

        if (state.ready && !alive.empty())
        {
            auto &[name, address] = alive[std::uniform_int_distribution<std::size_t>(0, alive.size() - 1)(state.random)];

            send_all(state, port, address, name, "sync");
        }
    });

    {
        std::scoped_lock lock(shared_mutex);
        active_loop = &loop;
        active_state = &state;
    }

    std::cout << "gossip on udp " << config.gossip_address << ":" << port << std::endl;
    loop.run();

    std::scoped_lock lock(shared_mutex);
    active_loop = nullptr;
    active_state = nullptr;
}

/**
 * A member admitted over HTTP
 */
void ansekai::network::gossip::admit(const std::string &name, const std::string &role, const std::string &region, uint16_t port, const std::string &certificate)
{
    std::scoped_lock lock(shared_mutex);

    if (active_loop == nullptr)
    {
        return;
    }

    active_loop->post([name, role, region, port, certificate]
    {
        // Runs on the loop, the state lives as long as it does
        // A server that just started or just set up may not be ready yet, the member waits for it instead of getting lost
        if (active_state != nullptr && active_state->ready)
        {
            apply(*active_state, {name, role, region, port, Status::Alive, 0, certificate});
            publish(*active_state);
        }
        else if (active_state != nullptr)
        {
            active_state->admitted.push_back({name, role, region, port, Status::Alive, 0, certificate});
        }
    });
}

/**
 * Stop hearing a member the main took out
 */
void ansekai::network::gossip::forget(const std::string &name)
{
    std::scoped_lock lock(shared_mutex);

    if (active_loop == nullptr)
    {
        return;
    }

    active_loop->post([name]
    {
        if (active_state != nullptr)
        {
            active_state->removed.insert(name);
            take_away(*active_state, name);
        }
    });
}

/**
 * Drop a member the main forgot
 */
void ansekai::network::gossip::drop(const std::string &name)
{
    std::scoped_lock lock(shared_mutex);

    if (active_loop == nullptr)
    {
        return;
    }

    active_loop->post([name]
    {
        if (active_state != nullptr)
        {
            take_away(*active_state, name);
        }
    });
}

/**
 * The health of every member
 */
std::map<std::string, Health> ansekai::network::gossip::health()
{
    std::scoped_lock lock(shared_mutex);

    return published;
}
