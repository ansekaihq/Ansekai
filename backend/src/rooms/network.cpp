#include "ansekai/rooms/network.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/data/leases.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/logs/logs.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/updating.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/plugins/vm.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/matching.hpp"
#include "ansekai/rooms/remote_data.hpp"
#include "ansekai/rooms/watch.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/usage.hpp"
#include "ansekai/metrics/metrics.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/worlds/worlds.hpp"

#include <openssl/evp.h>

#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <format>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::db::Database;
using ansekai::db::DatabaseError;
using ansekai::db::Transaction;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::rooms::network::Failure;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr double kBeatSlack = 10;                       // Seconds on top of the time since the last beat, clocks and the trip of the beat
constexpr double kMaxStepsInSecond = 128 * 257;         // A tick and its events at the highest rate
constexpr double kMaxRoomBytes = 32.0 * 1024 * 1024;    // Code, history and replica of one room
constexpr double kMaxRoomBytesInSecond = 125e6;         // A gigabit
constexpr std::size_t kMaxBeatLogs = 1000;              // Lines of one beat
constexpr std::size_t kMaxBeatLogSize = 2000;
constexpr std::string_view kMemberHeader = "X-Ansekai-Member";
constexpr std::string_view kTimeHeader = "X-Ansekai-Member-Time";
constexpr std::string_view kSignHeader = "X-Ansekai-Member-Sign";            // HMAC with the key of gossip, every member knows it, for builds from before member keys
constexpr std::string_view kSignatureHeader = "X-Ansekai-Member-Signature";  // Ed25519 with the key of the member, only it can make this one
constexpr std::string_view kReceiverHeader = "X-Ansekai-Receiver"; // Which member a call is for,
constexpr std::string_view kNonceHeader = "X-Ansekai-Nonce";       // a number it has once,
constexpr std::string_view kAddressedHeader = "X-Ansekai-Addressed"; // and the signature over both and the call
constexpr std::size_t kNonceBytes = 16;
constexpr int kAddressedFormat = 3; // Members of this format sign every call like that
constexpr int64_t kSignatureLife = 60; // Seconds a signed call stays good, clocks of servers are close enough for this
constexpr long kConnectSeconds = 3;
constexpr std::chrono::milliseconds kRound(250);
constexpr int kLostRounds = 20; // Rooms whose server went quiet are looked for every five seconds
constexpr std::chrono::seconds kLostAfter(30);
constexpr std::chrono::seconds kNeverTold(90); // A server may take a minute to load a big world before its room starts
constexpr std::chrono::seconds kBeatEvery(1);
constexpr unsigned kBeatThreads = 16;
constexpr std::size_t kMaxBeats = 1024;
constexpr long kNotAnAnswer = 502; // The status of an answer that is no JSON object
constexpr std::chrono::seconds kTurnWait(3);         // A trip waits this long for the one before it, the member asks again after a second
constexpr std::chrono::minutes kKeepTrips(10);       // The numbers of the trips of a member for a game, no trip is on its way that long
constexpr std::size_t kMaxNamesBefore = 8;           // Of a member that started again and again
constexpr std::size_t kMaxTripName = 64;
constexpr std::chrono::seconds kStuckFor(30);  // A write comes again for this long while something is in its way, then it is given up and the ones behind it go on
constexpr std::chrono::seconds kCallWaitsFor(7); // and for this long when a call waits for it, so the call has its answer in the time it always had
constexpr std::chrono::milliseconds kChangesWait(5000); // Changes of lent data wait this long in all for players that runs hold
constexpr std::chrono::milliseconds kLookForRow(500); // A write that comes again waits this long for its row,
constexpr int kPatientTry = 3;                 // and every third time all of them as long as the first time
constexpr std::chrono::seconds kOneByOneFor(5); // Writes that go one by one do it for this long in a trip
constexpr std::chrono::minutes kAloneFor(1);
constexpr std::chrono::seconds kLendFor(5);    // A trip lends data of players for this long, the member waits ten seconds for its answer
constexpr std::string_view kTripRoute = "/api/network/rooms/batch";
constexpr std::chrono::seconds kQuietFor(10); // A member that didn't answer the start of a room is asked for no other this long

// The code that runs a call of a room on another server here, with the rules of a plugin and in a transaction of its own
constexpr const char *kBridge = R"(
ansekai.rpc("bridge", function(ctx, params)
  local space = ansekai[params.module]
  local call = space and space[params.name]

  if type(call) ~= "function" then
    return { error = "there is no such call" }
  end

  local results = table.pack(pcall(call, table.unpack(params.arguments, 1, params.count)))

  if not results[1] then
    return { error = tostring(results[2]) }
  end

  local values = {}

  for index = 2, results.n do
    values[tostring(index - 1)] = results[index]
  end

  return { n = results.n - 1, values = values }
end)
)";

// Many calls of rooms on other servers in one run: reads of their copies, and writes that waited, in one transaction
constexpr const char *kReads = R"(
ansekai.rpc("calls", function(ctx, params)
  local answers = {}

  for index, wanted in ipairs(params.calls) do
    local space = ansekai[wanted.module]
    local call = space and space[wanted.name]

    if type(call) ~= "function" then
      answers[index] = { error = "there is no such call" }
    else
      local results = table.pack(pcall(call, table.unpack(wanted.arguments, 1, wanted.count)))

      if not results[1] then
        answers[index] = { error = tostring(results[2]) }
      else
        local values = {}

        for at = 2, results.n do
          values[tostring(at - 1)] = results[at]
        end

        answers[index] = { n = results.n - 1, values = values }
      end
    end
  end

  return { answers = answers }
end)
)";

constexpr std::size_t kMaxBatch = 512; // Calls in one trip, a server that has more sends them in the next one
constexpr std::size_t kWritesInRun = 64; // Writes in one run and transaction, a run has a time limit

namespace
{
    // What reads may do: a copy only keeps calls that change nothing
    const std::set<std::string, std::less<>> kReadCalls = {"realtime.get", "realtime.list", "data.get", "data.list", "cache.get"};

    const std::set<std::string, std::less<>> kModules = {"data", "realtime", "storage", "cache", "rooms", "mail"};

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string signed_text(std::string_view member, std::string_view time, std::string_view path, std::string_view body)
    {
        return std::string(member) + "\n" + std::string(time) + "\n" + std::string(path) + "\n" + std::string(body);
    }

    // A call for one member that is good once: the one it was sent to can't pass it on as if it was meant for another
    std::string addressed_text(std::string_view member, std::string_view receiver, std::string_view time, std::string_view nonce, std::string_view path, std::string_view body)
    {
        return "call\n" + std::string(receiver) + "\n" + std::string(nonce) + "\n" + signed_text(member, time, path, body);
    }

    // Nonces of the calls that came while their signatures are still good, false for one that was here already
    bool first_time(const std::string &nonce)
    {
        static std::mutex mutex;
        static std::set<std::string> seen;
        static std::deque<std::pair<std::chrono::steady_clock::time_point, std::string>> order;

        std::scoped_lock lock(mutex);
        auto now = std::chrono::steady_clock::now();

        while (!order.empty() && now - order.front().first > std::chrono::seconds(2 * kSignatureLife))
        {
            seen.erase(order.front().second);
            order.pop_front();
        }

        if (!seen.insert(nonce).second)
        {
            return false;
        }

        order.emplace_back(now, nonce);

        return true;
    }

    // Members that signed for a receiver once, whatever comes in their name without that is an old signature somebody else took out of a call
    bool addresses(const std::string &member, bool now)
    {
        static std::mutex mutex;
        static std::set<std::string> members;

        std::scoped_lock lock(mutex);

        if (now)
        {
            members.insert(member);
        }

        return members.contains(member);
    }

    std::mutex quiet_mutex;
    std::map<std::pair<std::string, std::string>, std::chrono::steady_clock::time_point> quiet_until; // By member, and by game for what only one game waited for

    // One handle for each thread, it keeps its connections open so the calls of rooms don't pay for TLS every time
    CURL *handle()
    {
        thread_local std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);

        curl_easy_reset(curl.get());

        return curl.get();
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::shared_ptr<const std::string> bridge()
    {
        static auto bytecode = std::make_shared<const std::string>(ansekai::plugins::compile(kBridge).bytecode);

        return bytecode;
    }

    std::shared_ptr<const std::string> reads()
    {
        static auto bytecode = std::make_shared<const std::string>(ansekai::plugins::compile(kReads).bytecode);

        return bytecode;
    }

    // How a call of a room on another server ended here
    enum class End
    {
        Done,
        Never, // It is wrong, the next time ends the same
        Later, // Something was in its way: a row somebody holds, a slow database, a deadlock
        Away   // There is no database now
    };

    struct Ran
    {
        json answer;
        End end = End::Done;
        bool slow = false; // Nothing was in its way, it took too long itself
        json unsaved = {}; // What it gave, when only the end of its transaction failed
    };

    End end_of(const DatabaseError &error)
    {
        return error.unavailable() ? End::Away : error.passes() ? End::Later : End::Never;
    }

    // Why a run of code ended without its work. The code only says that something went wrong, the connection knows what
    End end_of(const Database &database, const ansekai::plugins::RunResult &result)
    {
        if (const auto &failure = database.failure())
        {
            return end_of(*failure);
        }

        return result.outcome == ansekai::plugins::Outcome::TimedOut ? End::Later : End::Never;
    }

    // One run in a transaction of its own, its value or why there is none. What has to be saved with it comes last, only when the run is kept
    Ran run_saved(Database &database, const ansekai::plugins::Run &run, const ansekai::db::Limits &limits, const std::function<void()> &with_it)
    {
        json value;

        try
        {
            Transaction transaction(database, limits);
            ansekai::realtime::HeldChanges changes;
            auto result = ansekai::plugins::run(run);

            if (result.outcome != ansekai::plugins::Outcome::Done)
            {
                bool slow = database.failure() ? database.failure()->out_of_time() : result.outcome == ansekai::plugins::Outcome::TimedOut;

                return {{{"error", result.error.empty() ? "the call failed" : result.error}}, end_of(database, result), slow};
            }

            value = result.value;

            // The code caught what went wrong in it, nothing of it is kept
            if (!result.value.contains("error"))
            {
                with_it();
                transaction.commit();
                changes.release();
            }

            // What the call wrote to the logs belongs to the room, like why a mail didn't go out
            if (!result.logs.empty() && value.is_object())
            {
                value["logs"] = result.logs;
            }

            return {value};
        }
        catch (const DatabaseError &error)
        {
            return {{{"error", error.unavailable() ? "the database is unavailable" : "the database refused the changes"}}, end_of(error), error.out_of_time(), std::move(value)};
        }
    }

    // One call of a room, the answer as the room takes it
    Ran run_one(Database &database, const ansekai::players::GameAccess &access, const std::string &plugin, const std::string &module, const std::string &name, const json &arguments,
                const ansekai::db::Limits &limits, const std::function<void()> &with_it)
    {
        json params = {{"module", module}, {"name", name}, {"arguments", arguments}, {"count", arguments.size()}};

        return run_saved(database, {access, plugin, *bridge(), "rpc", "bridge", std::move(params), std::nullopt}, limits, with_it);
    }

    // The trips of a member for one game, one after the other. A trip can stand here longer than the member waits for it, then its writes come once more
    // with the next one: the numbers tell what was written, and a trip that is overtaken does nothing anymore
    struct Trips
    {
        std::timed_mutex turn;
        std::mutex mutex;               // For the names and numbers: a trip says that it is there before it has its turn
        std::string from;               // The name the member gave its side of the game, a new one when it started again
        std::deque<std::string> before; // Names it had before that
        uint64_t last = 0;              // The newest trip that came
        uint64_t written = 0;           // Writes up to this number are done
        std::string looked_for;         // The name whose number the database has was read, with its turn: this server may have started again since it was written
        std::string stuck;              // The write in front that something is in the way of, with its turn. Empty again once a write is done
        std::optional<std::chrono::steady_clock::time_point> held_since; // Since when, the first try was with the writes around it
        int tries = 0;                  // And how often it came again since then
        std::chrono::steady_clock::time_point alone_until; // The writes go one by one until then, one of them held up all of its run
        std::optional<std::chrono::steady_clock::time_point> changes_since; // Changes of lent data wait for a player somebody holds since then, under the mutex
        int changes_tries = 0;
        std::vector<ansekai::logs::Line> untold;       // What went wrong in a trip that could tell nobody, under the mutex
        std::chrono::steady_clock::time_point used_at; // Under the mutex of the list
    };

    // What a trip says about itself, a member from before this names nothing
    struct TripName
    {
        std::string from;
        uint64_t number = 0;
        bool parts = false; // The member takes an answer that says how many of its writes are done, the others come again with its next trip
    };

    std::shared_ptr<Trips> trips_of(const std::string &member, const std::string &game)
    {
        static std::mutex mutex;
        static std::map<std::string, std::shared_ptr<Trips>> all;
        static auto cleaned = std::chrono::steady_clock::now();

        std::scoped_lock lock(mutex);
        auto now = std::chrono::steady_clock::now();

        if (now - cleaned > std::chrono::minutes(1))
        {
            cleaned = now;
            std::erase_if(all, [now](const auto &entry) { return entry.second.use_count() == 1 && now - entry.second->used_at > kKeepTrips; });
        }

        auto &trips = all[member + "\n" + game];

        if (!trips)
        {
            trips = std::make_shared<Trips>();
        }

        trips->used_at = now;

        return trips;
    }

    uint64_t number_in(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_unsigned() ? field->get<uint64_t>() : 0;
    }

    std::optional<TripName> name_of(const json &body)
    {
        auto trip = body.find("trip");
        std::string from = trip != body.end() && trip->is_object() ? text_field(*trip, "from") : "";

        if (from.empty() || from.size() > kMaxTripName)
        {
            return std::nullopt;
        }

        auto parts = trip->find("parts");

        return TripName{from, number_in(*trip, "number"), parts != trip->end() && parts->is_boolean() && parts->get<bool>()};
    }

    // A trip is there. False for one that is late: the member gave up on it and sent others since, or started again
    bool came(Trips &trips, const TripName &name)
    {
        std::scoped_lock lock(trips.mutex);

        if (std::ranges::find(trips.before, name.from) != trips.before.end() || (name.from == trips.from && name.number <= trips.last))
        {
            return false;
        }

        if (name.from != trips.from)
        {
            if (!trips.from.empty())
            {
                trips.before.push_back(std::exchange(trips.from, name.from));
            }

            if (trips.before.size() > kMaxNamesBefore)
            {
                trips.before.pop_front();
            }

            trips.from = name.from;
            trips.written = 0;
        }

        trips.last = name.number;

        return true;
    }

    // Did another trip come after this one, nobody waits for this one anymore
    bool overtaken(Trips &trips, const std::optional<TripName> &name)
    {
        std::scoped_lock lock(trips.mutex);

        return name && (name->from != trips.from || name->number != trips.last);
    }

    // Was the write done with a trip before; one without a number never was. The numbers of a member that started again are other ones
    bool written_before(Trips &trips, const std::optional<TripName> &name, uint64_t number)
    {
        std::scoped_lock lock(trips.mutex);

        return name && number != 0 && name->from == trips.from && number <= trips.written;
    }

    void write_done(Trips &trips, const std::optional<TripName> &name, uint64_t number)
    {
        std::scoped_lock lock(trips.mutex);

        if (name && name->from == trips.from)
        {
            trips.written = std::max(trips.written, number);
        }
    }

    // What the database says is done, after a start of this server and when it is unclear whether the last transaction went through
    void look_up_written(Database &database, Trips &trips, const std::string &member, const std::string &game, const TripName &name)
    {
        if (trips.looked_for == name.from)
        {
            return;
        }

        // It started again: what was in the way of its earlier self is no part of the time its writes have now
        trips.stuck.clear();
        trips.held_since.reset();
        trips.tries = 0;
        trips.alone_until = {};

        auto rows = database.query("SELECT number FROM room_writes WHERE game_id = $1 AND node = $2 AND name = $3", {game, member, name.from});

        if (!rows.empty())
        {
            write_done(trips, name, std::stoull(*rows.front()[0]));
        }

        // The names it had before, their last trips were long done
        database.query("DELETE FROM room_writes WHERE game_id = $1 AND node = $2 AND name <> $3 AND at < now() - interval '1 day'", {game, member, name.from});
        trips.looked_for = name.from;
    }

    // Save with the writes up to which one they are done. Nobody else touches this row, and it comes last
    void keep_written(Database &database, const std::string &member, const std::string &game, const std::optional<TripName> &name, const json &last)
    {
        uint64_t number = number_in(last, "number");

        if (!name || number == 0 || number > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
        {
            return;
        }

        database.query("INSERT INTO room_writes (game_id, node, name, number) VALUES ($1, $2, $3, $4) "
                       "ON CONFLICT (game_id, node, name) DO UPDATE SET number = GREATEST(room_writes.number, EXCLUDED.number), at = now()",
                       {game, member, name->from, std::to_string(number)});
    }

    // Something is in the way of the write in front: is that so for longer than this
    bool stuck_too_long(Trips &trips, const TripName &name, const json &write, std::chrono::steady_clock::time_point began, std::chrono::seconds most)
    {
        std::string stuck = name.from + " " + std::to_string(number_in(write, "number"));

        // Another one than the last that was stuck: that one got through without its server hearing of it, or the server started again
        if (!trips.stuck.empty() && trips.stuck != stuck)
        {
            trips.held_since.reset();
        }

        trips.stuck = std::move(stuck);
        trips.held_since = trips.held_since.value_or(began);

        return std::chrono::steady_clock::now() - *trips.held_since >= most;
    }

    // The one that was stuck is done or given up
    void stuck_no_more(Trips &trips)
    {
        trips.stuck.clear();
        trips.held_since.reset();
        trips.tries = 0;
    }

    // The player a call of the data module is about, empty for the others
    std::string player_in(const json &call)
    {
        auto arguments = call.find("arguments");

        return text_field(call, "module") == "data" && arguments != call.end() && arguments->is_array() && !arguments->empty() && arguments->front().is_string()
                   ? ansekai::db::id(arguments->front().get<std::string>())
                   : "";
    }

    // The same player, or the same module for what isn't about a player
    bool alike(const json &one, const json &other)
    {
        return text_field(one, "module") == text_field(other, "module") && player_in(one) == player_in(other);
    }

    // Does somebody hold the player or the numbers of its game now
    bool is_held(Database &database, const std::string &game, const std::string &player)
    {
        if (player.empty())
        {
            return false;
        }

        Transaction transaction(database);

        return !database
                    .query("SELECT 1 WHERE (EXISTS (SELECT 1 FROM players WHERE id = $2) AND (SELECT 1 FROM players WHERE id = $2 FOR UPDATE SKIP LOCKED) IS NULL) "
                           "OR (EXISTS (SELECT 1 FROM game_storage WHERE game_id = $1) AND (SELECT 1 FROM game_storage WHERE game_id = $1 FOR UPDATE SKIP LOCKED) IS NULL)",
                           {game, player})
                    .empty();
    }

    // Has a call to see what a write does, its room made it after that write. A room that is opened may read anything its code wrote before
    bool follows(const json &call, const json &write)
    {
        return text_field(call, "module") == "rooms" || alike(call, write);
    }

    // A server of 1.18 and before gives up the writes of a trip with any answer but a good one, only those of a trip without an answer come again.
    // It is known by its calls, they have no number of their own. When a trip of it can't run now it hears nothing
    bool gives_up_writes(const Request &request)
    {
        return request.path == kTripRoute && request.header(kNonceHeader).empty() && ansekai::network::homes::in_network(std::string(request.header(kMemberHeader)));
    }

    // What a trip brings home after its writes and calls: the data of players, the leases it keeps and the values it reads. An answer only when the trip ends here
    std::optional<Response> lend_and_read(Database &database, const json &body, json &reply, const std::string &member, const ansekai::players::GameAccess &access, Trips &trips,
                                          const std::optional<TripName> &name, const std::vector<json> &left)
    {
        std::string game = text_field(body, "game");
        const json asked = body.value("calls", json::array());
        const json wanted = body.value("reads", json::array());
        const json leases = body.value("leases", json::array());

        // The data of players the rooms of the member start to use, many in one trip. Data that another member holds comes back here first, and that one may
        // be slow: the trip ends where nobody waits for it anymore, and lends the rest another time when it took too long
        if (leases.is_array() && !leases.empty() && leases.size() <= kMaxBatch)
        {
            auto until = std::chrono::steady_clock::now() + kLendFor;
            json granted = json::array();

            for (const json &lease : leases)
            {
                if (overtaken(trips, name))
                {
                    return ansekai::http::busy_response();
                }

                // The data of a player isn't lent while a write of its room to it waits, that one would come after the changes under the lease
                std::string player = text_field(lease, "player");
                bool waits = std::ranges::any_of(left, [&player](const json &write) { return player_in(write) == ansekai::db::id(player); });
                auto given = !waits && std::chrono::steady_clock::now() < until ? ansekai::data::leases::grant(database, game, player, member, name ? name->from : "") : std::nullopt;

                granted.push_back(given ? *given : json(nullptr));
            }

            reply["leases"] = granted;
        }

        if (body.contains("renew") && body["renew"].is_object())
        {
            // Leases go back after the last writes of their rooms, the member brings those again too
            reply["kept"] = ansekai::data::leases::renew(database, member, body["renew"].value("keep", json::array()),
                                                         left.empty() ? body["renew"].value("release", json::array()) : json::array());
        }

        json calls = json::array();

        // The member keeps copies of what it reads: changes of those go to it from now on
        auto watch = [&](const json &call)
        {
            std::string kind = text_field(call, "module") + "." + text_field(call, "name");

            if (!kReadCalls.contains(kind) || !call.contains("arguments") || !call["arguments"].is_array())
            {
                return;
            }

            const json &arguments = call["arguments"];
            auto text = [&arguments](std::size_t index) { return arguments.size() > index && arguments[index].is_string() ? arguments[index].get<std::string>() : ""; };
            std::string module = text_field(call, "module");

            ansekai::rooms::watch::want(member, game, module == "realtime" ? "realtime " + text(0) : module == "data" ? "data " + text(0) : "cache " + text(0) + " " + text(1));
        };

        for (const json &call : asked.is_array() ? asked : json::array())
        {
            watch(call);
        }

        for (const json &read : wanted)
        {
            std::string kind = text_field(read, "module") + "." + text_field(read, "name");

            if (!kReadCalls.contains(kind) || !read.contains("arguments") || !read["arguments"].is_array())
            {
                return error_response(400, "invalid_request");
            }

            watch(read);

            calls.push_back({{"module", text_field(read, "module")}, {"name", text_field(read, "name")}, {"arguments", read["arguments"]}, {"count", read["arguments"].size()}});
        }

        if (!calls.empty())
        {
            // The revision and the stamp before the reads: a change after them that reaches the member is newer than what it reads here
            reply["revision"] = ansekai::realtime::current_revision(database, game);
            reply["stamp"] = ansekai::rooms::watch::stamp();

            Transaction transaction(database, ansekai::plugins::run_limits());
            auto result = ansekai::plugins::run({access, "rooms", *reads(), "rpc", "calls", json{{"calls", calls}}, std::nullopt});

            reply["reads"] = result.outcome == ansekai::plugins::Outcome::Done && result.value.contains("answers") ? result.value["answers"] : json(nullptr);
        }

        return std::nullopt;
    }

    // What a server that keeps copies for the rooms of a game sends in one trip: the writes that waited, in order, each in a transaction of its own,
    // then the call that waits for an answer, then the reads of the copies. A write that fails is told in the logs of its room, it answered already
    Response home_batch(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        std::string game = text_field(body, "game");
        const json writes = body.value("writes", json::array());
        const json wanted = body.value("reads", json::array());
        const json changes = body.value("changes", json::array());

        if (!writes.is_array() || !wanted.is_array() || !changes.is_array() || writes.size() > kMaxBatch || wanted.size() > kMaxBatch || changes.size() > kMaxBatch)
        {
            return error_response(400, "invalid_request");
        }

        // Data that member holds needs no call back to it, what it changed came first in this trip
        struct Caller
        {
            explicit Caller(const std::string &member)
            {
                ansekai::data::leases::set_caller(member);
            }

            ~Caller()
            {
                ansekai::data::leases::set_caller("");
            }
        } caller(*member);

        auto &database = ansekai::db::thread_connection();

        // Only a game with a room on that server now, or one that just ended and may still have writes on their way:
        // a member that once ran a room of a game doesn't keep the data of that game open for good
        if (database.query("SELECT 1 FROM rooms WHERE game_id = $1 AND node = $2 AND (open OR closed_at > now() - interval '10 minutes') LIMIT 1", {game, *member}).empty())
        {
            return error_response(404, "room_not_found");
        }

        auto access = ansekai::players::find_access_by_id(database, game, "plugins");

        if (!access)
        {
            return error_response(404, "room_not_found");
        }

        auto trips = trips_of(*member, game);
        auto name = name_of(body);
        bool late = name && !came(*trips, *name);

        ansekai::usage::cpu::Scope cpu(game);
        std::map<std::string, std::string> templates;

        // What the developer reads of this trip. The writes it is about are done with, so what this trip can't tell goes out with the next one
        struct Lines
        {
            Trips &trips;
            std::vector<ansekai::logs::Line> list;

            explicit Lines(Trips &of) : trips(of)
            {
                std::scoped_lock lock(trips.mutex);

                list = std::exchange(trips.untold, {});
            }

            ~Lines()
            {
                std::scoped_lock lock(trips.mutex);

                trips.untold.insert(trips.untold.end(), std::make_move_iterator(list.begin()), std::make_move_iterator(list.end()));
                trips.untold.resize(std::min(trips.untold.size(), kMaxBeatLogs));
            }

            Lines(const Lines &) = delete;
            Lines &operator=(const Lines &) = delete;
        } lines(*trips);

        // Changes of data the member holds come first: the other writes of the trip were made after them
        json gone = json::array();
        json failed = json::array();
        auto tell_failed = [&]
        {
            for (const json &one : failed)
            {
                lines.list.push_back({game, "rooms", true, "a change of the data of a player didn't reach the game: " + one.dump(-1, ' ', false, json::error_handler_t::replace)});
            }
        };

        // Somebody holds a player whose data changed: a member that takes parts brings its writes again, and the rest of the trip goes on like beside a write
        // that waits. It comes again a moment later, so from then on this only looks whether the player is free
        const bool parts = name && name->parts;
        std::optional<std::chrono::steady_clock::time_point> changes_since;

        try
        {
            bool looks = false;

            {
                std::scoped_lock lock(trips->mutex);

                changes_since = trips->changes_since;
                trips->changes_tries = changes_since ? trips->changes_tries + 1 : 0;
                looks = parts && changes_since && trips->changes_tries % kPatientTry != 0;
            }

            ansekai::data::leases::write_changes(database, *member, game, changes, gone, failed, looks ? kLookForRow : kChangesWait);

            std::scoped_lock lock(trips->mutex);

            trips->changes_since = changes_since = std::nullopt;
        }
        catch (const ansekai::http::Busy &)
        {
            if (!parts)
            {
                tell_failed();
                throw;
            }

            std::scoped_lock lock(trips->mutex);

            trips->changes_since = changes_since = trips->changes_since.value_or(std::chrono::steady_clock::now());
        }
        catch (const std::exception &)
        {
            tell_failed();
            throw;
        }

        bool changes_wait = changes_since.has_value();

        tell_failed();

        // The rest waits for the trip before it. Changes don't: they have numbers of their own, also those of a trip that is late, and the home may be
        // about to take the data of a player and holds what the trip before this one waits for
        const json asked = body.value("calls", json::array());
        const json leases = body.value("leases", json::array());
        auto some = [](const json &list) { return list.is_array() && !list.empty(); };
        std::unique_lock<std::timed_mutex> turn;

        if (!late && (some(writes) || some(asked) || (name && some(leases))))
        {
            turn = std::unique_lock(trips->turn, kTurnWait);
            late = !turn || overtaken(*trips, name);
        }

        auto write_lines = [&database, &lines]
        {
            if (!lines.list.empty())
            {
                ansekai::logs::write(database, "room", lines.list);
                lines.list.clear();
            }
        };

        // The member sent another one since or sends this one again
        if (late)
        {
            write_lines();
            return ansekai::http::busy_response();
        }

        auto template_of = [&](const std::string &room)
        {
            auto found = templates.find(room);

            if (found == templates.end())
            {
                auto rows = database.query("SELECT template_name FROM rooms WHERE id = $1 AND game_id = $2 AND node = $3", {room, game, *member});

                found = templates.emplace(room, rows.empty() ? "" : *rows.front()[0]).first;
            }

            return found->second;
        };

        // Calls go in runs of many, each run one transaction; a run the database refused goes again one call at a time,
        // so one bad call can't take the others with it. Gives the answers of the calls, and tells which ones are done as it goes.
        // It stops where the trip is overtaken: the member may have the data of a player by now that a call of this trip would write.
        // And it stops at a write that something is in the way of when the member brings that one again, and where the database is gone: what wasn't saved is
        // never told as done. A member from before that knows only all or nothing, its writes would be done again up to this one with every trip:
        // that one is told in the logs and the others go on
        End stopped = End::Done;
        const auto began = std::chrono::steady_clock::now();

        if (name && some(writes))
        {
            look_up_written(database, *trips, *member, game, *name);
        }

        auto run_all = [&](const std::vector<json> &list, bool of_writes, const std::function<void(const json &)> &ran)
        {
            std::vector<json> answers;
            std::vector<json> held; // Writes of a member that takes no parts that something was in the way of
            const bool waits = of_writes && parts;
            const bool careful = waits && std::chrono::steady_clock::now() < trips->alone_until;
            const auto in_full = ansekai::plugins::write_limits().lock;
            std::optional<std::size_t> followed; // Writes in front of this one have a call that has to see one of them or one behind them

            // Is there a call in this trip that can't go on while the writes from this one on are left
            auto waited_for = [&](std::size_t index)
            {
                if (!followed)
                {
                    followed = 0;

                    for (std::size_t last = asked.is_array() && !asked.empty() ? list.size() : 0; last > 0 && *followed == 0; last--)
                    {
                        followed = std::ranges::any_of(asked, [&](const json &call) { return call.is_object() && follows(call, list[last - 1]); }) ? last : 0;
                    }
                }

                return index < *followed;
            };

            // Writes that come again go one by one and mostly only look whether their row is free now, the calls of the trip wait for this. But a row that many
            // want is never free at a look, only who stands in line for it gets it: every few tries all of them wait for it together, like the first time
            trips->tries += careful ? 1 : 0;

            const bool again = careful && (trips->tries % kPatientTry != 0 || waited_for(0));

            // How long a write waits for its row, one that a call waits for has the rest of the time of that call
            auto lock_of = [&](std::size_t index)
            {
                if (!again)
                {
                    // Many writes for one held row would take longer than a member waits that sends all of them again then: the ones after the first only look
                    return std::ranges::any_of(held, [&](const json &write) { return alike(list[index], write); }) ? kLookForRow : in_full;
                }

                if (!waited_for(index))
                {
                    return kLookForRow;
                }

                auto left = kCallWaitsFor - (std::chrono::steady_clock::now() - trips->held_since.value_or(began));

                return std::clamp(std::chrono::duration_cast<std::chrono::milliseconds>(left), kLookForRow, std::max(in_full, kLookForRow));
            };

            for (std::size_t first = 0, end = 0; first < list.size() && !late && stopped == End::Done; first = end)
            {
                // What the cache did stays when a run is undone, and doing it again would count twice: its calls have runs of their own, and none is made again
                const bool of_cache = !of_writes && text_field(list[first], "module") == "cache";
                // A mail has one too: why it didn't go out belongs to the logs of its room and of no other
                const bool of_mail = !of_writes && text_field(list[first], "module") == "mail";

                // Each alone, so one that fails says so and not the ones before it
                end = std::min(list.size(), first + (of_cache || of_mail ? 1 : kWritesInRun));

                for (std::size_t index = first + 1; !of_writes && index < end; index++)
                {
                    std::string module = text_field(list[index], "module");

                    end = module == "cache" || module == "mail" ? index : end;
                }

                json calls = json::array();

                for (std::size_t index = first; index < end; index++)
                {
                    calls.push_back({{"module", text_field(list[index], "module")}, {"name", text_field(list[index], "name")}, {"arguments", list[index]["arguments"]},
                                     {"count", list[index]["arguments"].size()}});
                }

                auto done_with = [&](std::size_t index)
                {
                    return [&, index]
                    {
                        if (of_writes)
                        {
                            keep_written(database, *member, game, name, list[index]);
                        }
                    };
                };

                json done;
                auto limits = ansekai::plugins::write_limits();

                if (!again)
                {
                    Ran all = run_saved(database, {*access, "rooms", *reads(), "rpc", "calls", json{{"calls", calls}}, std::nullopt}, limits, done_with(end - 1));

                    if (all.end == End::Done && all.answer.contains("answers") && all.answer["answers"].is_array())
                    {
                        done = std::move(all.answer["answers"]);

                        if (of_mail && !done.empty() && done[0].is_object() && all.answer.contains("logs"))
                        {
                            done[0]["logs"] = std::move(all.answer["logs"]);
                        }

                        trips->alone_until = waits ? std::chrono::steady_clock::time_point{} : trips->alone_until;
                    }
                    else if (of_cache)
                    {
                        // What it did in the cache is done, also when only the end of its transaction failed
                        const bool ran = all.unsaved.contains("answers") && all.unsaved["answers"].is_array() && !all.unsaved["answers"].empty();

                        done = json::array({ran ? all.unsaved["answers"][0] : all.answer.contains("error") ? all.answer : json{{"error", "the call failed"}}});
                    }
                    else if (all.end == End::Away)
                    {
                        stopped = End::Away;
                        break;
                    }
                    else if (all.end == End::Later && waits)
                    {
                        // Waiting once more now would take longer than the member waits for the trip: it comes again, and its writes go one by one then
                        trips->alone_until = std::chrono::steady_clock::now() + kAloneFor;
                        trips->held_since = trips->held_since.value_or(began);
                        stopped = End::Later;
                        break;
                    }
                }

                for (std::size_t index = first; index < end && !late; index++)
                {
                    if (done.is_array() && index - first < done.size())
                    {
                        answers.push_back(done[index - first]);
                        ran(list[index]);
                        continue;
                    }

                    // Each may stand in line for its row, the member doesn't wait for all of them after each other
                    if (again && std::chrono::steady_clock::now() - began > kOneByOneFor)
                    {
                        stopped = End::Later;
                        break;
                    }

                    limits.lock = lock_of(index);

                    Ran one = run_one(database, *access, "room " + template_of(text_field(list[index], "room")), text_field(list[index], "module"), text_field(list[index], "name"),
                                      list[index]["arguments"], limits, done_with(index));

                    // A write comes again with the next trip and everything behind it. When a call has to see it, or when it is only slow itself, no longer than
                    // the two tries it always had. A call hears what went wrong
                    if (one.end == End::Later && waits)
                    {
                        // A row that many want is waited for in two steps, that may end like a statement that is slow itself
                        bool slow = one.slow && !is_held(database, game, player_in(list[index]));

                        if (!slow && !stuck_too_long(*trips, *name, list[index], began, waited_for(index) ? kCallWaitsFor : kStuckFor))
                        {
                            stopped = End::Later;
                            break;
                        }
                    }
                    else if (one.end == End::Away)
                    {
                        stopped = End::Away;
                        break;
                    }

                    if (one.end == End::Later && of_writes)
                    {
                        held.push_back(list[index]);
                    }

                    answers.push_back(std::move(one.answer));
                    ran(list[index]);
                    late = overtaken(*trips, name);
                }

                late = late || overtaken(*trips, name);
            }

            return answers;
        };

        auto usable = [&](const json &call)
        {
            return !template_of(text_field(call, "room")).empty() && kModules.contains(text_field(call, "module")) && call.contains("arguments") && call["arguments"].is_array();
        };

        std::vector<json> good;

        // A write that was done with a trip before this one is an old value by now, a write of another server may have come after it
        for (const json &write : writes)
        {
            uint64_t number = write.is_object() ? number_in(write, "number") : 0;

            if (write.is_object() && usable(write) && !written_before(*trips, name, number))
            {
                good.push_back(write);
            }
        }

        // They were made after the changes
        std::vector<json> written = changes_wait ? std::vector<json>{} : run_all(good, true, [&trips, &name](const json &write)
        {
            write_done(*trips, name, number_in(write, "number"));

            if (!trips->stuck.empty())
            {
                stuck_no_more(*trips);
            }
        });

        if (stopped == End::Done && !late && !changes_wait && some(writes))
        {
            stuck_no_more(*trips);
        }

        for (std::size_t index = 0; index < written.size(); index++)
        {
            if (written[index].is_object() && written[index].contains("error"))
            {
                lines.list.push_back({game, template_of(text_field(good[index], "room")), true,
                                 text_field(good[index], "module") + "." + text_field(good[index], "name") + " didn't reach the data of the game: " + written[index]["error"].dump()});
            }
        }

        // The database is likely gone for the logs too, the next trip tells them. When it went away at the end of a transaction nobody knows whether that is saved
        if (stopped == End::Away)
        {
            trips->looked_for.clear();
            return error_response(503, "database_unavailable");
        }

        write_lines();

        if (late)
        {
            return ansekai::http::busy_response();
        }

        json reply = json::object();

        // The writes that come again. The rest of the trip goes on without them, but for what has to see them
        std::vector<json> left;

        if (changes_wait)
        {
            left = good;
            reply["written"] = 0;

            for (const json &change : changes)
            {
                left.push_back({{"module", "data"}, {"arguments", {change.is_object() ? text_field(change, "player") : ""}}});
            }
        }
        else if (stopped == End::Later)
        {
            left.assign(good.begin() + static_cast<std::ptrdiff_t>(written.size()), good.end());

            uint64_t first = number_in(left.front(), "number");

            if (first == 0)
            {
                return ansekai::http::busy_response();
            }

            reply["written"] = first - 1;
            stopped = End::Done;
        }

        // The member drops the data of these players now and not when it renews next, what it does to its copy meanwhile would be lost
        if (!gone.empty())
        {
            reply["gone"] = gone;
        }

        // Calls that wait for their answers, each in a transaction of its own and in the order they were made;
        // before the leases of this trip, so a call made before one is in the data it lends
        if (asked.is_array() && !asked.empty() && asked.size() <= kMaxBatch)
        {
            std::vector<json> list;
            std::vector<std::size_t> places;
            json answers = json::array();

            for (std::size_t index = 0; index < asked.size(); index++)
            {
                answers.push_back(json{{"error", "room_not_found"}});

                // It stands in line again at its server until the write it has to see is done or given up
                if (asked[index].is_object() && std::ranges::any_of(left, [&](const json &write) { return follows(asked[index], write); }))
                {
                    bool over = changes_since && std::chrono::steady_clock::now() - *changes_since >= kCallWaitsFor;

                    answers.back() = over ? json{{"error", "busy"}} : json(nullptr);
                }
                else if (asked[index].is_object() && usable(asked[index]))
                {
                    list.push_back(asked[index]);
                    places.push_back(index);
                }
            }

            std::vector<json> done = run_all(list, false, [](const json &) {});

            if (late)
            {
                return ansekai::http::busy_response();
            }

            // The ones before the database went away are saved and have their answers, the others didn't run
            for (std::size_t index = 0; index < places.size(); index++)
            {
                answers[places[index]] = index < done.size() ? done[index] : json{{"error", "database_unavailable"}};
            }

            reply["answers"] = answers;
        }

        // The rest is there for the next trip too. Once calls ran their answers go out whatever happens to it, whoever made them would do them again
        try
        {
            if (auto refused = lend_and_read(database, body, reply, *member, *access, *trips, name, left))
            {
                return *refused;
            }
        }
        catch (const std::exception &)
        {
            if (!reply.contains("answers"))
            {
                throw;
            }
        }

        return {.body = reply.dump()};
    }

    // The home of a game tells what changed in the paths this server keeps copies of
    Response changed(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object() || !body.contains("changes") || !body["changes"].is_array())
        {
            return error_response(404, "not_found");
        }

        ansekai::rooms::remote_data::changed(*member, text_field(body, "game"), body["changes"]);

        return {.body = "{}"};
    }

    // The home of a game takes back the data of a player that a room here holds, or only the changes it made to it
    Response take_data(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        auto wanted = [&body](const char *name, bool otherwise) { return body.contains(name) && body[name].is_boolean() ? body[name].get<bool>() : otherwise; };
        json answer = ansekai::rooms::remote_data::take(*member, text_field(body, "game"), text_field(body, "player"), text_field(body, "token"), wanted("release", true),
                                                        wanted("inline", false));

        return answer.contains("error") ? error_response(502, "changes_not_taken") : Response{.body = answer.dump(-1, ' ', false, json::error_handler_t::replace)};
    }

    // The home of a game writes data that a room here holds: it is done here and stays here
    Response apply_data(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object() || !body.contains("arguments") || !body["arguments"].is_array())
        {
            return error_response(404, "not_found");
        }

        json answer = ansekai::rooms::remote_data::apply(*member, text_field(body, "game"), text_field(body, "player"), text_field(body, "token"), text_field(body, "name"),
                                                         body["arguments"]);

        return answer.contains("answer") ? Response{.body = answer.dump()} : error_response(409, "not_held");
    }

    // The time a room may bill with this word of it: what went by since the last one, and ten seconds for words that come late. Those are there once for
    // the whole life of the room and not with every word: what a word uses of them is gone until time that wasn't used brings it back
    double time_of_room(const std::string &room, double seconds, const json &usage, double rate, bool ended)
    {
        struct Left
        {
            double slack = kBeatSlack;
            std::chrono::steady_clock::time_point at;
        };

        static std::mutex mutex;
        static std::map<std::string, Left> rooms;

        auto told = [&usage](const char *name)
        {
            auto field = usage.find(name);

            return field != usage.end() && field->is_number() ? std::max(field->get<double>(), 0.0) : 0.0;
        };

        // The seconds a room needs for what it says it did
        double needed = std::max({told("ticks") / std::max(rate, 1.0), told("micros") / 1e6, told("cpuMicros") / 1e6, told("byteSeconds") / kMaxRoomBytes, told("sent") / kMaxRoomBytesInSecond,
                                  told("received") / kMaxRoomBytesInSecond});
        std::scoped_lock lock(mutex);
        auto now = std::chrono::steady_clock::now();

        // Rooms nobody heard of anymore, looked for now and then and not for each room of a beat
        static std::chrono::steady_clock::time_point cleaned = now;

        if (now - cleaned > std::chrono::minutes(1))
        {
            cleaned = now;
            std::erase_if(rooms, [now](const auto &entry) { return now - entry.second.at > std::chrono::hours(1); });
        }

        Left &left = rooms[room];
        double passed = std::max(seconds, 0.0);
        double time = std::min(passed + left.slack, std::max(needed, passed));

        left.slack = std::clamp(left.slack + passed - std::min(needed, time), 0.0, static_cast<double>(kBeatSlack));
        left.at = now;

        if (ended)
        {
            rooms.erase(room);
        }

        return time;
    }

    // What a room used in all as its server says it, null for a server from before this
    json total_of(const json &entry)
    {
        auto total = entry.find("total");

        if (total == entry.end() || !total->is_object())
        {
            return nullptr;
        }

        json all = json::object();

        for (const char *name : {"ticks", "errors", "micros", "cpuMicros", "byteSeconds", "late", "sent", "received"})
        {
            auto field = total->find(name);

            all[name] = field != total->end() && field->is_number() ? std::max(field->get<double>(), 0.0) : 0.0;
        }

        return all;
    }

    // What a room used since this home counted it last. The answer of a beat may get lost: the next one says that use once more, and in all what the room used
    // until then, so the home counts what is above the total it has. Before the first one, and for a server from before this, it is what the beat says
    json fresh_use(const json &entry, const json &total, const std::optional<std::string> &before)
    {
        json usage = entry.contains("usage") && entry["usage"].is_object() ? entry["usage"] : json::object();
        json counted = before ? ansekai::core::stored_json(*before) : json(nullptr);

        if (!total.is_object() || !counted.is_object())
        {
            return usage;
        }

        for (const auto &[name, all] : total.items())
        {
            auto field = counted.find(name);

            usage[name] = std::max(all.get<double>() - (field != counted.end() && field->is_number() ? field->get<double>() : 0.0), 0.0);
        }

        return usage;
    }

    // The total of a room as it is kept: a beat that comes late says less than one before it, no field goes down. Before is the row as it was,
    // its total only counts when the last beat wrote it: a main on the build before this counts beats without it
    constexpr const char *kTotalBefore = "CASE WHEN told_at = beat_at THEN told_use END AS told";
    constexpr const char *kTotalKept = "(SELECT jsonb_object_agg(key, GREATEST(value::float8, COALESCE((before.told ->> key)::float8, 0))) FROM jsonb_each_text($5::jsonb))";

    // What a server that runs rooms of games here tells about them
    Response home_beat(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object())
        {
            return error_response(404, "not_found");
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<ansekai::logs::Line> lines;
        std::vector<ansekai::logs::Line> cheats;
        json close = json::array();

        // A member says what a room used, the bill of a game of another account rides on it: nothing below zero, and no more than the time
        // since the last word of that room allows. A room runs on one thread at a time and holds a few dozen megabytes
        auto take = [&](const json &entry, const json &usage, const std::string &game, const std::string &template_name, double seconds, int64_t rate, bool ended)
        {
            double time = time_of_room(text_field(entry, "id"), seconds, usage, static_cast<double>(rate), ended);
            auto bounded = [&usage](const char *name, double most)
            {
                auto field = usage.find(name);
                double value = field != usage.end() && field->is_number() ? field->get<double>() : 0;

                return static_cast<int64_t>(std::clamp(value, 0.0, most));
            };

            int64_t ticks = bounded("ticks", time * static_cast<double>(rate));
            int64_t micros = bounded("micros", time * 1e6);

            ansekai::usage::meter().add_ticks(game, ticks, bounded("errors", time * kMaxStepsInSecond), micros, bounded("cpuMicros", time * 1e6));
            ansekai::usage::meter().add_loop_memory(game, bounded("byteSeconds", time * kMaxRoomBytes), true);
            ansekai::metrics::remote_ticks(game, ticks, bounded("late", static_cast<double>(ticks)), bounded("errors", time * kMaxStepsInSecond));
            ansekai::metrics::remote_room_bytes(game, bounded("sent", time * kMaxRoomBytesInSecond), bounded("received", time * kMaxRoomBytesInSecond));

            for (const json &line : entry.value("logs", json::array()))
            {
                if (lines.size() < kMaxBeatLogs && line.is_object())
                {
                    lines.push_back({game, template_name, line.value("failed", false), line.value("message", std::string()).substr(0, kMaxBeatLogSize)});
                }
            }

            // A report the panel reads as JSON, one cut short or of another shape is no report
            for (const json &line : entry.value("cheats", json::array()))
            {
                std::string message = line.is_object() ? line.value("message", std::string()) : "";

                if (cheats.size() < kMaxBeatLogs && message.size() <= kMaxBeatLogSize && ansekai::core::parse_json(message).is_object())
                {
                    cheats.push_back({game, template_name, line.value("failed", false), message});
                }
            }
        };

        std::set<std::string> told;

        for (const json &entry : body.value("rooms", json::array()))
        {
            std::string id = text_field(entry, "id");

            // A room is in a beat once
            if (!told.insert(id).second)
            {
                continue;
            }

            int64_t players = entry.contains("players") && entry["players"].is_number_integer() ? std::max<int64_t>(entry["players"].get<int64_t>(), 0) : 0;
            json total = total_of(entry);
            auto rows = database.query(std::format("WITH before AS (SELECT id, COALESCE(beat_at, created_at) AS since, {} FROM rooms WHERE id = $1 AND node = $2 AND open FOR UPDATE) "
                                                   "UPDATE rooms SET players = $3, beat_at = now(), told_use = {}, told_at = CASE WHEN $4::bool THEN now() END FROM before WHERE rooms.id = before.id "
                                                   "RETURNING rooms.game_id, rooms.template_name, rooms.close_request, EXTRACT(EPOCH FROM now() - before.since), rooms.tick_rate, before.told::text",
                                                   kTotalBefore, kTotalKept),
                                       {ansekai::db::id(id), *member, std::to_string(players), total.is_object() ? "true" : "false", total.is_object() ? total.dump() : "{}"});

            // A room the home doesn't know as open anymore ends there too
            if (rows.empty())
            {
                close.push_back({{"id", id}, {"reason", "the home closed it"}});
                continue;
            }

            const auto &row = rows.front();

            take(entry, fresh_use(entry, total, row[5]), *row[0], *row[1], std::stod(*row[3]), std::stoll(*row[4]), false);

            if (rows.front()[2])
            {
                close.push_back({{"id", id}, {"reason", *rows.front()[2]}});
            }
        }

        // The end of a room is heard once, its last use comes with it
        for (const json &end : body.value("ended", json::array()))
        {
            json result = end.contains("result") ? end["result"] : json(nullptr);
            // A room the home closed already ran until then: its time ends there, and its result stays the one it closed with
            json total = total_of(end);
            auto rows = database.query(std::format("WITH before AS (SELECT id, COALESCE(beat_at, created_at) AS since, {} FROM rooms WHERE id = $1 AND node = $2 AND NOT ended_heard FOR UPDATE) ", kTotalBefore) +
                                       "UPDATE rooms SET open = false, closed_at = COALESCE(closed_at, now()), close_reason = COALESCE(close_reason, $3), "
                                       "result = CASE WHEN rooms.open THEN $4::jsonb ELSE COALESCE(rooms.result, $4::jsonb) END, players = 0, "
                                       "ended_heard = true, beat_at = now() FROM before WHERE rooms.id = before.id "
                                       "RETURNING rooms.game_id, rooms.template_name, EXTRACT(EPOCH FROM rooms.closed_at - before.since), rooms.tick_rate, before.told::text",
                                       {ansekai::db::id(text_field(end, "id")), *member, text_field(end, "reason"), result.dump()});

            if (!rows.empty())
            {
                const auto &row = rows.front();

                take(end, fresh_use(end, total, row[4]), *row[0], *row[1], std::stod(*row[2]), std::stoll(*row[3]), true);
            }
        }

        if (!lines.empty())
        {
            ansekai::logs::write(database, "room", lines);
        }

        if (!cheats.empty())
        {
            ansekai::logs::write(database, "cheat", cheats);
        }

        return {.body = json{{"close", close}}.dump()};
    }

    // The home of a game as the main knows it, empty when it knows no such game
    std::string home_of_game(Database &database, const std::string &game)
    {
        try
        {
            auto rows = database.query("SELECT home FROM games WHERE id = $1::uuid", {game});

            return rows.empty() ? "" : *rows.front()[0];
        }
        catch (const DatabaseError &)
        {
            return "";
        }
    }

    // Is the member the home of the game: only the main knows the home of every game, it is asked once for each game, the home of a game never changes
    // A member that only says it is the home would run its own code here for that game, and its calls would reach the data of the game on its real home
    bool is_home_of(const std::string &member, const std::string &game)
    {
        static std::mutex mutex;
        static std::map<std::string, std::string> homes;

        {
            std::scoped_lock lock(mutex);

            if (auto found = homes.find(game); found != homes.end())
            {
                return found->second == member;
            }
        }

        auto &database = ansekai::db::thread_connection();
        std::string home;

        if (ansekai::site::settings()->role == "main")
        {
            home = home_of_game(database, game);
        }
        else if (auto main = database.query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1"); !main.empty())
        {
            auto answer = ansekai::rooms::network::call(*main.front()[0], "/api/network/rooms/home", {{"game", game}});

            home = answer ? answer->value("home", std::string()) : "";
        }

        if (home.empty())
        {
            return false;
        }

        std::scoped_lock lock(mutex);

        homes[game] = home;

        return home == member;
    }

    // A member asks the main for the home of a game before it opens a room of it
    Response game_home(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::rooms::network::caller(request) || !body.is_object() || ansekai::site::settings()->role != "main")
        {
            return error_response(404, "not_found");
        }

        std::string home = home_of_game(ansekai::db::thread_connection(), text_field(body, "game"));

        return home.empty() ? error_response(404, "game_not_found") : Response{.body = json{{"home", home}}.dump()};
    }

    // The home of a game opens a room here
    constexpr uint64_t kWorldPiece = 8 * 1024 * 1024; // Of a world in one call, base64 makes it a third bigger and a call carries 32 MB

    std::string to_base64(std::string_view bytes)
    {
        std::string text(4 * ((bytes.size() + 2) / 3), '\0');
        int written = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(text.data()), reinterpret_cast<const unsigned char *>(bytes.data()), static_cast<int>(bytes.size()));

        text.resize(static_cast<std::size_t>(written));

        return text;
    }

    std::optional<std::string> from_base64(std::string_view text)
    {
        if (text.size() % 4 != 0)
        {
            return std::nullopt;
        }

        std::string bytes(3 * (text.size() / 4), '\0');
        int written = EVP_DecodeBlock(reinterpret_cast<unsigned char *>(bytes.data()), reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));

        if (written < 0)
        {
            return std::nullopt;
        }

        // The block counts the padding as zeros, the size comes back without them
        std::size_t padding = text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0;

        bytes.resize(static_cast<std::size_t>(written) - padding);

        return bytes;
    }

    // A piece of the file of a world: only for a member that runs an open room of this game with this world, another member learns nothing of the level
    Response world_piece(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object() || !body["offset"].is_number_unsigned())
        {
            return error_response(404, "not_found");
        }

        std::string game = text_field(body, "game");
        std::string hash = text_field(body, "hash");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(game) || database.query("SELECT 1 FROM rooms r JOIN room_template_versions v ON v.template_id = r.template_id AND v.version = r.version "
                                             "WHERE r.game_id = $1 AND r.node = $2 AND r.open AND v.world_hash = $3 LIMIT 1",
                                             {game, *member, hash})
                                     .empty())
        {
            return error_response(404, "not_found");
        }

        std::string object = ansekai::worlds::object_name(game, hash);
        auto size = ansekai::storage::object_size(object);
        uint64_t offset = body["offset"].get<uint64_t>();

        if (!size || offset > *size)
        {
            return error_response(404, "not_found");
        }

        uint64_t length = std::min(kWorldPiece, *size - offset);
        auto bytes = length == 0 ? std::optional<std::string>("") : ansekai::storage::get_object(object, kWorldPiece, std::pair(offset, length));

        if (!bytes)
        {
            return error_response(500, "storage_failed");
        }

        return {.body = json{{"size", *size}, {"bytes", to_base64(*bytes)}}.dump()};
    }

    Response room_start(const Request &request)
    {
        auto member = ansekai::rooms::network::caller(request);
        json body = ansekai::core::parse_json(request.body);

        if (!member || !body.is_object() || !is_home_of(*member, text_field(body, "game")))
        {
            return error_response(404, "not_found");
        }

        auto started = ansekai::rooms::start_remote(body, *member);

        return started ? Response{.status = 201, .body = "{}"} : error_response(400, started.error());
    }

    // Only the home of the game of a room lets players in, adds them or closes it, another member gets nothing here
    bool from_home(const Request &request, const json &body)
    {
        auto member = ansekai::rooms::network::caller(request);

        return member && body.is_object() && ansekai::rooms::homed_by(text_field(body, "room"), *member);
    }

    Response room_join(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!from_home(request, body))
        {
            return error_response(404, "not_found");
        }

        auto entry = ansekai::rooms::join(text_field(body, "game"), text_field(body, "room"), text_field(body, "player"));

        if (!entry)
        {
            return error_response(entry.error() == "room_not_found" ? 404 : entry.error() == "room_full" ? 409 : 403, entry.error());
        }

        return {.body = json{{"ticket", entry->ticket}, {"webtransport", entry->webtransport}}.dump()};
    }

    Response room_add(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!from_home(request, body))
        {
            return error_response(404, "not_found");
        }

        bool added = ansekai::rooms::add_player(ansekai::db::thread_connection(), text_field(body, "game"), text_field(body, "room"), text_field(body, "player"));

        return added ? Response{.body = "{}"} : error_response(404, "room_not_found");
    }

    Response room_close(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!from_home(request, body))
        {
            return error_response(404, "not_found");
        }

        ansekai::rooms::close_here(text_field(body, "room"), text_field(body, "reason"));

        return {.body = "{}"};
    }

    // Rooms of another server tell their home how they are, a home that didn't take it gets it with the next beat
    void send_beat(const std::string &home, const json &beat)
    {
        bool taken = false;

        try
        {
            auto answer = ansekai::rooms::network::call(home, "/api/network/rooms/beat", beat);

            // A home that rests after calls without an answer is still told: the rooms would be closed there meanwhile, and the first beat
            // that arrives ends the rest for the data of the rooms too
            if (answer || answer.error().status != 0)
            {
                ansekai::network::homes::asked(home, true);
            }

            taken = answer.has_value();

            // A home closes the rooms of its own games and no others
            for (const json &close : taken ? answer->value("close", json::array()) : json::array())
            {
                if (std::string room = text_field(close, "id"); ansekai::rooms::homed_by(room, home))
                {
                    ansekai::rooms::close_here(room, text_field(close, "reason"));
                }
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "the beat to " << home << " failed: " << error.what() << std::endl;
        }

        if (!taken)
        {
            ansekai::rooms::return_beat(home, beat);
        }
    }

    // The beats go beside matching and each home has a thread of its own, so one that is slow or gone stops no other: a home that hears nothing
    // from a room for half a minute closes it
    void beat(std::stop_token stop)
    {
        std::mutex mutex;
        std::condition_variable_any wake;
        std::set<std::string> busy;
        ansekai::core::ThreadPool pool(kBeatThreads, kMaxBeats);
        std::unique_lock lock(mutex);

        while (!wake.wait_for(lock, stop, kBeatEvery, [] { return false; }) && !stop.stop_requested())
        {
            try
            {
                for (auto &[home, told] : ansekai::rooms::collect_beats(busy))
                {
                    bool queued = pool.submit([&mutex, &busy, home, told]
                    {
                        // Free again however the beat ends, a home that stays busy would hear no other one
                        struct Done
                        {
                            std::mutex &mutex;
                            std::set<std::string> &busy;
                            const std::string &home;

                            ~Done()
                            {
                                std::scoped_lock lock(mutex);

                                busy.erase(home);
                            }
                        } done{mutex, busy, home};

                        send_beat(home, told);
                    });

                    if (queued)
                    {
                        busy.insert(home);
                    }
                    else
                    {
                        ansekai::rooms::return_beat(home, told);
                    }
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "beats failed: " << error.what() << std::endl;
            }
        }

        // The jobs of the pool end on the lock
        lock.unlock();
    }
} // namespace

namespace
{
    // Calls that do nothing the second time. Trips with writes and calls, beats, new rooms and writes on lent data aren't among them
    bool repeatable(std::string_view path, const json &body)
    {
        static const std::set<std::string_view> kPaths = {"/api/network/rooms/home", "/api/network/rooms/join", "/api/network/rooms/add", "/api/network/rooms/close",
                                                          "/api/network/rooms/changed", "/api/network/worlds/piece", "/api/network/data/take"};
        auto none = [&body](const char *name)
        {
            auto list = body.find(name);

            return list == body.end() || list->empty();
        };

        // The changes of lent data have numbers, leases and copies are what they are the second time too
        return kPaths.contains(path) || (path == "/api/network/rooms/batch" && none("writes") && none("calls"));
    }

    // A trip that goes once more on another way, null for the calls that have no number. Every trip leaves the number after its own free for this
    json second_way(std::string_view path, const json &body)
    {
        auto trip = body.find("trip");

        if (path != kTripRoute || trip == body.end() || number_in(*trip, "number") == 0)
        {
            return nullptr;
        }

        json second = body;

        second["trip"]["number"] = number_in(*trip, "number") + 1;

        return second;
    }

    // The answer of a member, the same over HTTP and over the transport of the network
    std::expected<json, Failure> finish(long status, const std::string &answer)
    {
        json parsed = ansekai::core::parse_json(answer);

        if (status < 200 || status >= 300)
        {
            return std::unexpected(Failure{status, parsed.is_discarded() ? json(nullptr) : parsed});
        }

        // A good answer is an object, everybody here reads its fields; one without a body has none
        if (!answer.empty() && !parsed.is_object())
        {
            return std::unexpected(Failure{kNotAnAnswer, nullptr});
        }

        return answer.empty() ? json::object() : parsed;
    }
} // namespace

/**
 * A long list in parts
 */
std::vector<json> ansekai::rooms::network::parts(const json &list)
{
    std::vector<json> parts;
    std::size_t bytes = 0;

    for (const json &entry : list)
    {
        std::size_t size = ansekai::core::text_size(entry);

        if (parts.empty() || bytes + size > kMaxCallList)
        {
            parts.push_back(json::array());
            bytes = 0;
        }

        parts.back().push_back(entry);
        bytes += size;
    }

    return parts;
}

/**
 * Sign and send a call to a member
 */
std::expected<json, Failure> ansekai::rooms::network::call(const std::string &member, std::string_view path, const json &body, std::chrono::milliseconds timeout)
{
    auto started = std::chrono::steady_clock::now();

    auto settings = ansekai::site::settings();
    std::string text = body.dump(-1, ' ', false, json::error_handler_t::replace);
    std::string time = std::to_string(now_seconds());
    std::string url = address(member) + std::string(path);
    ansekai::http::Collected answer;
    long status = 0;

    // Each way the call goes is signed for itself and has a nonce of its own: one that failed half way may have arrived
    auto headers_of = [&]
    {
        ansekai::network::peers::Headers list = {{std::string(kMemberHeader), settings->node_name}, {std::string(kTimeHeader), time}};

        // The key of gossip only for members from before member keys, a network past them reads only the signature
        if (ansekai::network::protocol::readable(1))
        {
            list.emplace_back(kSignHeader, ansekai::auth::hmac_sha256_hex(settings->gossip_key, signed_text(settings->node_name, time, path, text)));
        }

        if (!settings->member_private.empty())
        {
            list.emplace_back(kSignatureHeader, ansekai::auth::sign(settings->member_private, signed_text(settings->node_name, time, path, text)));
        }

        if (!settings->member_private.empty())
        {
            std::string nonce = ansekai::auth::random_token(kNonceBytes);

            list.emplace_back(kReceiverHeader, member);
            list.emplace_back(kNonceHeader, nonce);
            list.emplace_back(kAddressedHeader, ansekai::auth::sign(settings->member_private, addressed_text(settings->node_name, member, time, nonce, path, text)));
        }

        return list;
    };

    // The transport of the network first, HTTP when it can't take the call
    auto peer = ansekai::network::peers::call(member, "POST", path, headers_of(), text, "application/json", timeout);

    if (peer)
    {
        return finish(peer->status, peer->body);
    }

    bool arrived = peer.error() != ansekai::network::peers::Missed::Unsent;

    if (arrived && !repeatable(path, body))
    {
        return std::unexpected(Failure{0, nullptr, true});
    }

    // HTTP gets what is left of the time, a member that didn't answer on the transport won't on HTTP sooner
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(timeout - (std::chrono::steady_clock::now() - started));

    if (left < std::chrono::milliseconds(100))
    {
        return std::unexpected(Failure{0, nullptr, arrived});
    }

    // The home may be at the trip already. With the number it has it would be an old one that nobody waits for, with the next one this is the trip that counts
    if (json second = arrived ? second_way(path, body) : json(nullptr); !second.is_null())
    {
        text = second.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    CURL *curl = handle();
    curl_slist *list = curl_slist_append(nullptr, "Content-Type: application/json");

    for (const auto &[name, value] : headers_of())
    {
        list = curl_slist_append(list, (name + ": " + value).c_str());
    }

    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> sent(list, curl_slist_free_all);

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, sent.get());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, text.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(text.size()));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, std::min<long>(kConnectSeconds * 1000, static_cast<long>(left.count())));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(left.count()));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ansekai::http::collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &answer);

    if (CURLcode result = curl_easy_perform(curl); result != CURLE_OK)
    {
        bool sent_nothing = result == CURLE_COULDNT_CONNECT || result == CURLE_COULDNT_RESOLVE_HOST || result == CURLE_SSL_CONNECT_ERROR || result == CURLE_PEER_FAILED_VERIFICATION;

        return std::unexpected(Failure{0, nullptr, arrived || !sent_nothing});
    }

    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    return finish(status, answer.body);
}

/**
 * The member that signed a call
 */
std::optional<std::string> ansekai::rooms::network::caller(const Request &request)
{
    auto settings = ansekai::site::settings();
    std::string member(request.header(kMemberHeader));
    std::string time(request.header(kTimeHeader));
    std::string sign(request.header(kSignHeader));
    int64_t seconds = 0;

    if (member.empty() || settings->gossip_key.empty() || std::from_chars(time.data(), time.data() + time.size(), seconds).ec != std::errc())
    {
        return std::nullopt;
    }

    if (std::abs(now_seconds() - seconds) > kSignatureLife)
    {
        return std::nullopt;
    }

    // Only this server holds its own key, a call that names it came from someone else: the key of gossip would let any member speak for the main
    if (member == settings->node_name)
    {
        return std::nullopt;
    }

    // A member with a key signs with it: the key of gossip is known to every member and would let one speak for another
    // Only a member the network knows that has no key yet, a build from before member keys, still signs with the key of gossip
    std::string key = ansekai::network::member_key(member);

    if (!key.empty())
    {
        std::string receiver(request.header(kReceiverHeader));
        std::string nonce(request.header(kNonceHeader));

        if (!receiver.empty() || !nonce.empty())
        {
            bool good = receiver == settings->node_name && nonce.size() == kNonceBytes * 2 &&
                        ansekai::auth::verify_signature(key, addressed_text(member, receiver, time, nonce, request.path, request.body), request.header(kAddressedHeader)) &&
                        first_time(member + " " + nonce);

            return good && addresses(member, true) ? std::optional(member) : std::nullopt;
        }

        // A build from before calls named their receiver. Gossip knows which format a member speaks, from itself: one that went back to the release
        // before speaks the old one again. While gossip knows nothing what it did before counts
        auto health = ansekai::network::gossip::health();
        auto found = health.find(member);
        int newest = found != health.end() ? found->second.newest : 0;

        if (newest == 0 ? addresses(member, false) : newest >= kAddressedFormat)
        {
            return std::nullopt;
        }

        return ansekai::auth::verify_signature(key, signed_text(member, time, request.path, request.body), request.header(kSignatureHeader)) ? std::optional(member)
                                                                                                                                             : std::nullopt;
    }

    if (!ansekai::network::known_member(member) || !ansekai::network::protocol::readable(1))
    {
        return std::nullopt;
    }

    std::string expected = ansekai::auth::hmac_sha256_hex(settings->gossip_key, signed_text(member, time, request.path, request.body));

    if (!ansekai::auth::same_text(expected, sign))
    {
        return std::nullopt;
    }

    return member;
}

/**
 * A member that said nothing to the start of a room
 */
void ansekai::rooms::network::set_quiet(const std::string &member, bool quiet, const std::string &game)
{
    std::pair key(member, game);
    std::scoped_lock lock(quiet_mutex);

    std::erase_if(quiet_until, [&key, now = std::chrono::steady_clock::now()](const auto &entry) { return entry.first == key || entry.second < now; });

    if (quiet)
    {
        quiet_until[key] = std::chrono::steady_clock::now() + kQuietFor;
    }
}

/**
 * Did it say nothing a moment ago
 */
bool ansekai::rooms::network::is_quiet(const std::string &member, const std::string &game)
{
    std::scoped_lock lock(quiet_mutex);

    return std::ranges::any_of(std::array{std::string(), game}, [&member](const std::string &one)
    {
        auto found = quiet_until.find({member, one});

        return found != quiet_until.end() && found->second > std::chrono::steady_clock::now();
    });
}

/**
 * A healthy member of a region
 */
std::optional<std::string> ansekai::rooms::network::pick(Database &database, const std::string &region, const std::string &game)
{
    auto settings = ansekai::site::settings();
    auto health = ansekai::network::gossip::health();
    std::optional<std::string> best;
    std::optional<std::string> doubtful; // Missed a ping or didn't answer a start lately, it is only taken when nothing healthy is there
    int64_t fewest = 0;

    // The server of the region with the fewest rooms of this home, the home only knows its own
    for (const auto &row : database.query("SELECT m.name, (SELECT count(*) FROM rooms r WHERE r.node = m.name AND r.open) FROM network_members m "
                                          "WHERE m.region = $1 AND m.name <> $2 ORDER BY m.joined_at",
                                          {region, settings->node_name}))
    {
        auto found = health.find(*row[0]);
        int64_t count = std::stoll(*row[1]);
        std::string status = found != health.end() ? found->second.status : "";

        // A member that updates lets its rooms end and takes no new ones
        if (found != health.end() && found->second.update != 0)
        {
            continue;
        }

        bool quiet = is_quiet(*row[0], game);

        if (status == "alive" && !quiet && (!best || count < fewest))
        {
            best = *row[0];
            fewest = count;
        }
        else if ((status == "suspect" || (status == "alive" && quiet)) && !doubtful)
        {
            doubtful = *row[0];
        }
    }

    return best ? best : doubtful;
}

/**
 * The regions of the network
 */
json ansekai::rooms::network::regions(Database &database)
{
    auto settings = ansekai::site::settings();
    auto health = ansekai::network::gossip::health();
    std::map<std::string, json> regions;

    for (const auto &row : database.query("SELECT name, region FROM network_members WHERE region <> '' ORDER BY joined_at"))
    {
        auto found = health.find(*row[0]);
        bool self = *row[0] == settings->node_name;
        bool healthy = self || (found != health.end() && found->second.status == "alive");
        // A healthy server that updates still runs its rooms but opens no new ones
        bool open = healthy && (self ? !ansekai::network::updating::state().active : found->second.update == 0);
        json &region = regions[*row[1]];

        if (region.is_null())
        {
            region = {{"name", *row[1]}, {"servers", 0}, {"healthy", 0}, {"open", 0}, {"probe", nullptr}};
        }

        region["open"] = region["open"].get<int>() + (open ? 1 : 0);

        region["servers"] = region["servers"].get<int>() + 1;
        region["healthy"] = region["healthy"].get<int>() + (healthy ? 1 : 0);

        // This server answers under the address the client already has, the others under their own
        if (healthy && (self || region["probe"].is_null()))
        {
            region["probe"] = self ? "" : address(*row[0]);
        }
    }

    // A server outside of a network still has its own region, even one without a name
    if (!regions.contains(settings->region))
    {
        regions[settings->region] = {{"name", settings->region}, {"servers", 1}, {"healthy", 1}, {"open", ansekai::network::updating::state().active ? 0 : 1}, {"probe", ""}};
    }

    json list = json::array();

    for (auto &[name, region] : regions)
    {
        list.push_back(std::move(region));
    }

    return list;
}

/**
 * Send the beats now
 */
void ansekai::rooms::network::send_beats_now()
{
    std::vector<std::jthread> threads;

    for (auto &[home, told] : ansekai::rooms::collect_beats())
    {
        threads.emplace_back([home, told] { send_beat(home, told); });
    }
}

/**
 * Where clients reach a member
 */
std::string ansekai::rooms::network::address(const std::string &member)
{
    return ansekai::network::url_of(member);
}

/**
 * Beats, lost rooms and matching
 */
void ansekai::rooms::network::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    std::jthread beats([](std::stop_token beats_stop) { beat(beats_stop); });
    auto listening_since = std::chrono::steady_clock::now(); // A beat could be written here ever since

    for (int64_t round = 0; !wake.wait_for(lock, stop, kRound, [] { return false; }); round++)
    {
        try
        {
            auto &database = ansekai::db::thread_connection();

            // An error of one part leaves the other its turn
            try
            {
                matching::run(database);
            }
            catch (const std::exception &error)
            {
                auto *problem = dynamic_cast<const DatabaseError *>(&error);

                if (problem != nullptr && problem->unavailable())
                {
                    throw;
                }

                std::cerr << "matching failed: " << error.what() << std::endl;
            }

            // A room whose server stopped telling about it is gone, its players hear nothing from it anyway. A server that just started or had no database
            // heard nobody meanwhile, the rooms get their time again. A room that never told is one whose server still loads its world
            if (round % kLostRounds == 0 && std::chrono::steady_clock::now() - listening_since > kLostAfter)
            {
                database.query("UPDATE rooms SET open = false, closed_at = now(), close_reason = 'the server of the room stopped answering', players = 0 "
                               "WHERE open AND node <> $1 AND beat_at < now() - $2 * interval '1 second' "
                               "AND (beat_at > created_at OR created_at < now() - $3 * interval '1 second')",
                               {ansekai::site::settings()->node_name, std::to_string(kLostAfter.count()), std::to_string(kNeverTold.count())});
            }
        }
        catch (const DatabaseError &error)
        {
            // Without the database no beat was written either
            if (error.unavailable())
            {
                listening_since = std::chrono::steady_clock::now();
            }

            std::cerr << "rooms failed: " << error.what() << std::endl;
        }
        catch (const std::exception &error)
        {
            std::cerr << "rooms failed: " << error.what() << std::endl;
        }
    }
}

/**
 * The file of a world from the home of its game
 */
std::optional<std::string> ansekai::rooms::network::fetch_world(const std::string &home, const std::string &game_id, const std::string &hash)
{
    std::string file;
    uint64_t size = 1;

    while (file.size() < size)
    {
        auto answer = call(home, "/api/network/worlds/piece", {{"game", game_id}, {"hash", hash}, {"offset", file.size()}}, std::chrono::seconds(20));

        if (!answer || !(*answer)["size"].is_number_unsigned() || !(*answer)["bytes"].is_string())
        {
            return std::nullopt;
        }

        size = (*answer)["size"].get<uint64_t>();
        auto piece = from_base64((*answer)["bytes"].get<std::string>());

        // A home that says more than a world may be, or sends nothing, is no file
        if (size > ansekai::worlds::kMaxFileSize || !piece || (piece->empty() && file.size() < size))
        {
            return std::nullopt;
        }

        file += *piece;
    }

    return file.size() == size ? std::optional(std::move(file)) : std::nullopt;
}

/**
 * Add the routes that members call on each other
 */
void ansekai::rooms::network::add_routes(Router &router)
{
    auto add = [&router](const char *path, Response (*handler)(const Request &))
    {
        router.add("POST", path, handler, RouteMode::Blocking);
    };

    router.set_unheard(gives_up_writes);

    add("/api/network/rooms/batch", home_batch);
    add("/api/network/data/take", take_data);
    add("/api/network/rooms/changed", changed);
    add("/api/network/data/apply", apply_data);
    add("/api/network/rooms/beat", home_beat);
    add("/api/network/rooms/start", room_start);
    add("/api/network/rooms/home", game_home);
    add("/api/network/rooms/join", room_join);
    add("/api/network/rooms/add", room_add);
    add("/api/network/rooms/close", room_close);
    add("/api/network/worlds/piece", world_piece);
}
