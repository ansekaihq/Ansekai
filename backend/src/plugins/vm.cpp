#include "ansekai/plugins/vm.hpp"

#include "ansekai/cache/routes.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/text.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/order.hpp"
#include "ansekai/plugins/history.hpp"
#include "ansekai/plugins/physics.hpp"
#include "ansekai/plugins/replica.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/storage/routes.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/usage/cpu.hpp"

#include "Luau/Compiler.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using ansekai::db::DatabaseError;
using ansekai::plugins::Compiled;
using ansekai::plugins::Handler;
using ansekai::plugins::Inspection;
using ansekai::plugins::LoopMachine;
using ansekai::plugins::Outcome;
using ansekai::plugins::Run;
using ansekai::plugins::RunResult;
using ansekai::plugins::Tick;
using ansekai::plugins::TickResult;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
// A build with a sanitizer runs code many times slower, its times stretch as much so the tests see what a release does
#if defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define ANSEKAI_SLOWDOWN 10
#endif
#endif
#ifndef ANSEKAI_SLOWDOWN
#define ANSEKAI_SLOWDOWN 1
#endif
constexpr int kSlowdown = ANSEKAI_SLOWDOWN;

constexpr std::size_t kMaxMemory = 8 * 1024 * 1024;
constexpr std::chrono::milliseconds kMaxCodeTime(100);
constexpr std::chrono::seconds kMaxTotalTime(5); // The database has its own waits, this ends a run that only waits
constexpr int kMaxApiCalls = 100;
constexpr std::size_t kMaxLoopMemory = 16 * 1024 * 1024; // A loop keeps its state, so it gets more
constexpr int kMaxLoopApiCalls = 50;
constexpr std::chrono::seconds kMaxLoopTotalTime(1); // One step that only waits must not hold a thread for long
constexpr std::chrono::milliseconds kRunStatement(3000); // One statement of a plugin, the time of a run is only looked at between them
constexpr std::chrono::milliseconds kStepStatement(1000);
constexpr std::chrono::milliseconds kRowWait(1000); // For a row that another run holds
constexpr std::chrono::seconds kLastWordTime(5);    // A leave and a stop come once, what they save would be lost
constexpr std::chrono::milliseconds kLastWordWait(4000);
constexpr std::chrono::milliseconds kWriteWait(4500); // Below the time of a run, a write that got its row later than that is undone anyway
constexpr const char *kNoHome = "the home of the game didn't answer";
constexpr const char *kSlowDatabase = "the database took too long";
constexpr std::size_t kMaxLogs = 20;
constexpr std::size_t kMaxLogSize = 500;
constexpr std::size_t kMaxErrorSize = 2000; // Code can throw a text of megabytes, the logs and the panel show its start
constexpr std::size_t kMaxResultSize = 64 * 1024;
constexpr int kMaxDepth = 32;
constexpr int kMinEverySeconds = 60;
constexpr int kMaxEverySeconds = 30 * 24 * 60 * 60;
constexpr int kMaxRoomMessages = 1000;           // That a room sends in one step
constexpr std::size_t kMaxRoomBytes = 4u << 20;   // Of them, a broadcast counts once for each player
constexpr std::size_t kMaxRpcs = 256; // Of one plugin, each is a row and a line in the panel
constexpr std::size_t kMaxJobs = 64; // Of one plugin, thousands would each take a place in the queue of runs every minute
constexpr double kMaxSafeInteger = 9007199254740992.0;
constexpr std::size_t kMaxCodeSize = 64;
constexpr char kTurnMarker = 0; // Its address is what a handler yields while it waits for the turn on Player Data
constexpr const char *kTurnWrapper = R"(
local raw, busy, marker = ...

return function(...)
  while busy() do
    coroutine.yield(marker)
  end

  return raw(...)
end
)";
constexpr int kTurnsInStep = 4;
constexpr std::size_t kMaxWaitingHandlers = 1024; // Of one room, eight seconds of ticks at 128 and about a kilobyte each; more calls wait for the home where they are
constexpr std::array<std::string_view, 3> kHooks = {"player.registered", "player.signed_in", "player.verified"};

namespace
{
    // An error for the code of the plugin, it can catch this one with pcall
    struct ApiError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    struct Context
    {
        const ansekai::players::GameAccess *access = nullptr; // Empty while the top of the code runs
        bool loop = false; // A loop offers other things than a plugin
        ansekai::plugins::RoomLink *room = nullptr; // The room of the code, a room is a loop with players
        const std::function<void()> *before_data = nullptr;
        int max_api_calls = kMaxApiCalls;
        std::size_t max_memory = kMaxMemory;
        std::size_t memory = 0;
        std::size_t peak = 0; // The most that Luau and physics held together, a run pays for it
        Clock::time_point deadline;
        Clock::time_point give_up;
        Clock::duration waited = Clock::duration::zero(); // Time in the calls to the server
        bool timed_out = false;
        bool database_failed = false;
        std::string database_problem; // Why, for the logs of the game
        bool waited_for_data = false; // The database was slow or away
        bool inspecting = false;      // The code is about to be published, what runs already keeps what it has
        int api_calls = 0;
        int room_messages = 0;        // Sent by a room in one step, its players read them all
        std::size_t room_bytes = 0;
        std::optional<std::string> failure; // What ansekai.fail said, a pcall can't hide it
        std::vector<Handler> handlers;
        std::map<std::string, int> references; // Functions of the handlers
        std::optional<ansekai::players::GameAccess> realtime; // Its rules, read once when a run needs them
        std::optional<ansekai::players::GameAccess> storage;
        std::vector<std::string> logs;
        std::unique_ptr<ansekai::plugins::physics::Host> physics = std::make_unique<ansekai::plugins::physics::Host>(); // Its worlds share the memory above
        lua_State *yieldable = nullptr; // The handler of a room on another server that may wait for its home while the room goes on
        std::shared_future<json> yielded;  // What that handler waits for since it yielded
        lua_State *data_turn = nullptr;    // The handler whose call on Player Data waits, the others reach Player Data after it ended
    };

    Context &context_of(lua_State *state)
    {
        return *static_cast<Context *>(lua_callbacks(state)->userdata);
    }

    // Every byte of the machine passes through here, a table that grows too much gets an error and not the whole server
    void *allocate(void *data, void *pointer, std::size_t old_size, std::size_t new_size)
    {
        auto *context = static_cast<Context *>(data);

        if (new_size == 0)
        {
            std::free(pointer);
            context->memory -= old_size;

            return nullptr;
        }

        // Physics holds memory of the same machine, the two together have the limit
        if (context->memory - old_size + new_size + static_cast<std::size_t>(std::max<int64_t>(context->physics->bytes, 0)) > context->max_memory)
        {
            return nullptr;
        }

        void *moved = std::realloc(pointer, new_size);

        if (moved != nullptr)
        {
            context->memory += new_size - old_size;
            context->peak = std::max(context->peak, context->memory + static_cast<std::size_t>(std::max<int64_t>(context->physics->bytes, 0)));
        }

        return moved;
    }

    // Runs in every loop and every call, this is what ends a loop that never ends
    void interrupt(lua_State *state, int garbage_collector)
    {
        // The collector can't take an error at this moment, the next check comes soon
        if (garbage_collector >= 0)
        {
            return;
        }

        Context &context = context_of(state);
        Clock::time_point now = Clock::now();

        if (now > context.deadline || now > context.give_up)
        {
            context.timed_out = true;
            luaL_errorL(state, "the plugin ran out of time");
        }
    }

    // A leave or a stop, it comes once
    bool last_word(const std::string &phase)
    {
        return phase == "leave" || phase == "stop";
    }

    bool valid_name(std::string_view name)
    {
        return name.size() <= kMaxCodeSize && ansekai::data::valid_key(name);
    }

    bool valid_code(std::string_view code)
    {
        if (code.empty() || code.size() > kMaxCodeSize)
        {
            return false;
        }

        for (char letter : code)
        {
            if (!((letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '_'))
            {
                return false;
            }
        }

        return true;
    }

    json read_json(lua_State *state, int index, int depth, std::size_t &left);

    // A table can hold the same table many times, each one is copied again, so the size is counted while reading and not after
    // What is counted is the least the JSON can come to, so a value under a limit is never refused for it
    void spend(std::size_t &left, std::size_t size)
    {
        if (size > left)
        {
            throw ApiError("this value is too big");
        }

        left -= size;
    }

    json read_table(lua_State *state, int index, int depth, std::size_t &left)
    {
        if (depth > kMaxDepth)
        {
            throw ApiError("this table is too deep");
        }

        // A table that was big once takes long to walk even when it is empty, and the same one can be in here thousands of times
        interrupt(state, -1);

        int absolute = lua_absindex(state, index);
        int length = lua_objlen(state, absolute);
        int count = 0;
        json object = json::object();

        luaL_checkstack(state, 4, "this table is too deep");
        lua_pushnil(state);

        while (lua_next(state, absolute) != 0)
        {
            count++;

            std::string key;

            if (lua_type(state, -2) == LUA_TSTRING)
            {
                key = lua_tostring(state, -2);
            }
            else if (lua_type(state, -2) == LUA_TNUMBER)
            {
                key = json(lua_tonumber(state, -2)).dump();
                key = key.ends_with(".0") ? key.substr(0, key.size() - 2) : key;
            }
            else
            {
                lua_pop(state, 2);
                throw ApiError("only strings and numbers can be keys");
            }

            spend(left, key.size() + 3);
            object[key] = read_json(state, -1, depth + 1, left);
            lua_pop(state, 1);
        }

        // An empty table can't say what it is, a list is the safer guess for a save
        if (count != length)
        {
            return object;
        }

        json list = json::array();

        for (int position = 1; position <= length; position++)
        {
            list.push_back(std::move(object[std::to_string(position)]));
        }

        return list;
    }

    json read_json(lua_State *state, int index, int depth, std::size_t &left)
    {
        spend(left, 2);

        switch (lua_type(state, index))
        {
        case LUA_TNIL:
            return nullptr;
        case LUA_TBOOLEAN:
            return lua_toboolean(state, index) != 0;
        case LUA_TSTRING:
        {
            std::size_t size = 0;
            const char *text = lua_tolstring(state, index, &size);

            spend(left, size + 2);
            return std::string(text, size);
        }
        case LUA_TNUMBER:
        {
            double number = lua_tonumber(state, index);

            if (!std::isfinite(number))
            {
                throw ApiError("this number can't be saved");
            }

            if (number == std::floor(number) && std::abs(number) < kMaxSafeInteger)
            {
                return static_cast<int64_t>(number);
            }

            return number;
        }
        case LUA_TTABLE:
            return read_table(state, index, depth, left);
        case LUA_TVECTOR:
            throw ApiError("a vector can't be saved or sent as JSON, give it as a table of x, y and z");
        default:
            throw ApiError("functions and threads can't be saved");
        }
    }

    // Nothing server code gives as JSON is bigger than the result of a run, a call with a smaller limit gives it
    json read_json(lua_State *state, int index, std::size_t limit = kMaxResultSize)
    {
        std::size_t left = limit;

        return read_json(state, index, 0, left);
    }

    void push_json(lua_State *state, const json &value)
    {
        luaL_checkstack(state, 3, "this value is too deep");

        if (value.is_boolean())
        {
            lua_pushboolean(state, value.get<bool>() ? 1 : 0);
        }
        else if (value.is_number())
        {
            lua_pushnumber(state, value.get<double>());
        }
        else if (value.is_string())
        {
            const auto &text = value.get_ref<const std::string &>();

            lua_pushlstring(state, text.data(), text.size());
        }
        else if (value.is_array())
        {
            lua_createtable(state, static_cast<int>(value.size()), 0);

            int position = 1;

            for (const json &item : value)
            {
                push_json(state, item);
                lua_rawseti(state, -2, position++);
            }
        }
        else if (value.is_object())
        {
            lua_createtable(state, 0, static_cast<int>(value.size()));

            for (const auto &[key, item] : value.items())
            {
                push_json(state, item);
                lua_setfield(state, -2, key.c_str());
            }
        }
        else
        {
            lua_pushnil(state);
        }
    }

    std::string text_argument(lua_State *state, int index)
    {
        std::size_t size = 0;
        const char *text = luaL_checklstring(state, index, &size);

        return std::string(text, size);
    }

    std::optional<int64_t> version_argument(lua_State *state, int index)
    {
        if (lua_isnoneornil(state, index))
        {
            return std::nullopt;
        }

        // A double outside of int64 or NaN has no integer, casting it is undefined
        double version = luaL_checknumber(state, index);

        if (!std::isfinite(version) || version < 0 || version > 9e15)
        {
            luaL_errorL(state, "a version is a whole number");
        }

        return static_cast<int64_t>(version);
    }

    // A plugin belongs to one game, a player id from another game must not open a door there
    std::string player_argument(lua_State *state, Context &context, int index)
    {
        std::string player = ansekai::db::id(text_argument(state, index));

        if (ansekai::db::thread_connection().query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, context.access->game_id}).empty())
        {
            throw ApiError("no such player in this game");
        }

        return player;
    }

    std::string key_argument(lua_State *state, int index)
    {
        std::string key = text_argument(state, index);

        if (!ansekai::data::valid_key(key))
        {
            throw ApiError("invalid_key_name");
        }

        return key;
    }

    void check_write(ansekai::data::Write result)
    {
        switch (result)
        {
        case ansekai::data::Write::VersionConflict:
            throw ApiError("version_conflict");
        case ansekai::data::Write::TooManyKeys:
            throw ApiError("too_many_keys");
        case ansekai::data::Write::NotANumber:
            throw ApiError("not_a_number");
        case ansekai::data::Write::StorageFull:
            throw ApiError("storage_full");
        case ansekai::data::Write::NoPlayer:
            throw ApiError("player_not_found");
        case ansekai::data::Write::Done:
            break;
        }
    }

    int data_get(lua_State *state, Context &context)
    {
        std::string player = player_argument(state, context, 1);
        auto entry = ansekai::data::get_entry(ansekai::db::thread_connection(), context.access->game_id, player, key_argument(state, 2));

        if (!entry)
        {
            lua_pushnil(state);
            return 1;
        }

        push_json(state, ansekai::core::stored_json(entry->value));

        return 1;
    }

    int data_list(lua_State *state, Context &context)
    {
        std::string player = player_argument(state, context, 1);
        json values = json::object();

        for (const auto &entry : ansekai::data::list_entries(ansekai::db::thread_connection(), context.access->game_id, player))
        {
            values[entry.key] = ansekai::core::stored_json(entry.value);
        }

        push_json(state, values);

        return 1;
    }

    int data_set(lua_State *state, Context &context)
    {
        std::string player = player_argument(state, context, 1);
        std::string key = key_argument(state, 2);
        json value = read_json(state, 3);
        std::string text = value.dump();

        if (!ansekai::data::storable(value) || text.size() > ansekai::data::kMaxValueSize)
        {
            throw ApiError("value_too_large");
        }

        ansekai::data::Entry entry;

        check_write(ansekai::data::set_entry(ansekai::db::thread_connection(), context.access->game_id, player, key, text, version_argument(state, 4), entry));

        return 0;
    }

    int data_delete(lua_State *state, Context &context)
    {
        std::string player = player_argument(state, context, 1);

        lua_pushboolean(state, ansekai::data::delete_entry(ansekai::db::thread_connection(), context.access->game_id, player, key_argument(state, 2), std::nullopt) ? 1 : 0);

        return 1;
    }

    int data_increment(lua_State *state, Context &context)
    {
        std::string player = player_argument(state, context, 1);
        std::string key = key_argument(state, 2);
        double amount = luaL_optnumber(state, 3, 1);

        if (!std::isfinite(amount))
        {
            throw ApiError("invalid_amount");
        }

        ansekai::data::Entry entry;

        check_write(ansekai::data::increment_entry(ansekai::db::thread_connection(), context.access->game_id, player, key, json(amount).dump(), entry));
        push_json(state, ansekai::core::stored_json(entry.value));

        return 1;
    }

    // The key of the whole game, or of one player when the code names one
    ansekai::cache::Key cache_key(lua_State *state, Context &context, int key_index, const json &player)
    {
        std::string name = key_argument(state, key_index);

        if (player.is_null())
        {
            return {context.access->game_id, "", name};
        }

        if (!player.is_string())
        {
            throw ApiError("player must be an id");
        }

        lua_pushstring(state, player.get<std::string>().c_str());
        std::string id = player_argument(state, context, lua_gettop(state));
        lua_pop(state, 1);

        return {context.access->game_id, id, name};
    }

    json options_argument(lua_State *state, int index)
    {
        json options = lua_isnoneornil(state, index) ? json::object() : read_json(state, index);

        if (!options.is_object())
        {
            throw ApiError("options must be a table");
        }

        return options;
    }

    ansekai::cache::Write cache_write(const json &options)
    {
        ansekai::cache::Write write;
        std::string tier = options.value("tier", std::string("memory"));
        auto named = ansekai::cache::tier_named(tier);
        int64_t ttl = options.contains("ttl") && options["ttl"].is_number_integer() ? options["ttl"].get<int64_t>() : 0;

        if (!named || ttl < 0 || ttl > ansekai::cache::kMaxTtlSeconds || (options.contains("ttl") && !options["ttl"].is_number_integer()))
        {
            throw ApiError("invalid_options");
        }

        write.tier = *named;
        write.ttl_seconds = ttl;
        write.only_new = options.value("onlyIfAbsent", false);

        return write;
    }

    void check_cache(ansekai::cache::Result result)
    {
        switch (result)
        {
        case ansekai::cache::Result::NotANumber:
            throw ApiError("not_a_number");
        case ansekai::cache::Result::Full:
            throw ApiError("cache_full");
        case ansekai::cache::Result::Failed:
            throw ApiError("cache_unavailable");
        case ansekai::cache::Result::Exists:
        case ansekai::cache::Result::Done:
            break;
        }
    }

    int cache_get(lua_State *state, Context &context)
    {
        json player = lua_isnoneornil(state, 2) ? json(nullptr) : read_json(state, 2);
        auto entry = ansekai::cache::get(cache_key(state, context, 1, player));

        if (!entry)
        {
            lua_pushnil(state);
            return 1;
        }

        push_json(state, ansekai::core::stored_json(entry->value));

        return 1;
    }

    int cache_set(lua_State *state, Context &context)
    {
        json options = options_argument(state, 3);
        ansekai::cache::Key key = cache_key(state, context, 1, options.value("player", json(nullptr)));
        ansekai::cache::Write write = cache_write(options);
        json value = read_json(state, 2);

        write.value = value.dump();

        if (!ansekai::data::storable(value) || write.value.size() > ansekai::cache::kMaxValueSize)
        {
            throw ApiError("value_too_large");
        }

        ansekai::cache::Entry entry;
        ansekai::cache::Result result = ansekai::cache::set(ansekai::cache::owner_of(ansekai::db::thread_connection(), context.access->game_id, write.tier), key, write, entry);

        check_cache(result);
        lua_pushboolean(state, result == ansekai::cache::Result::Done ? 1 : 0); // False when only a new key was asked for and it was there

        return 1;
    }

    // A value of a parameter as a text: a number is written like a person would, everything that is no single value is a slip of the code
    std::string parameter_text(const json &value, const std::string &name)
    {
        if (value.is_string())
        {
            return value.get<std::string>();
        }

        if (value.is_boolean())
        {
            return value.get<bool>() ? "true" : "false";
        }

        if (value.is_number_float() && std::isfinite(value.get<double>()) && std::trunc(value.get<double>()) == value.get<double>() && std::abs(value.get<double>()) < 1e15)
        {
            return std::to_string(static_cast<int64_t>(value.get<double>()));
        }

        if (!value.is_number())
        {
            throw ApiError("the parameter " + name.substr(0, 40) + " must be a text or a number");
        }

        return value.dump();
    }

    // ansekai.mail.send(player, {from, template, language, params, key}): true, or false and why. It breaks nothing when a mail can't go out, the logs of the game say it
    int mail_send(lua_State *state, Context &context)
    {
        ansekai::game_mail::Order order{.player = text_argument(state, 1), .from = "", .template_name = "", .language = "", .params = {}, .key = ""};
        json options = options_argument(state, 2);

        for (const auto &[name, value] : options.items())
        {
            std::string *field = name == "from" ? &order.from : name == "template" ? &order.template_name : name == "language" ? &order.language : name == "key" ? &order.key : nullptr;

            if (name == "params" && (value.is_object() || (value.is_array() && value.empty())))
            {
                for (const auto &[parameter, given] : value.items())
                {
                    order.params.emplace(parameter, parameter_text(given, parameter));
                }
            }
            else if (field != nullptr && value.is_string())
            {
                *field = value.get<std::string>();
            }
            else
            {
                throw ApiError("mail.send takes from, template, language, params and key");
            }
        }

        auto placed = ansekai::game_mail::place(ansekai::db::thread_connection(), context.access->game_id, order);

        // The same line a thousand times says no more than once
        if (std::string line = ansekai::game_mail::log_line(placed); !line.empty() && !std::ranges::contains(context.logs, line) && context.logs.size() < kMaxLogs)
        {
            context.logs.push_back(line);
        }

        lua_pushboolean(state, placed.done ? 1 : 0);

        if (placed.word.empty())
        {
            return 1;
        }

        lua_pushlstring(state, placed.word.data(), placed.word.size());

        return 2;
    }

    int cache_delete(lua_State *state, Context &context)
    {
        json player = lua_isnoneornil(state, 2) ? json(nullptr) : read_json(state, 2);

        lua_pushboolean(state, ansekai::cache::remove(cache_key(state, context, 1, player)) ? 1 : 0);

        return 1;
    }

    int cache_increment(lua_State *state, Context &context)
    {
        double amount = luaL_optnumber(state, 2, 1);
        json options = options_argument(state, 3);
        ansekai::cache::Key key = cache_key(state, context, 1, options.value("player", json(nullptr)));

        if (!std::isfinite(amount))
        {
            throw ApiError("invalid_amount");
        }

        ansekai::cache::Entry entry;

        check_cache(ansekai::cache::increment(ansekai::cache::owner_of(ansekai::db::thread_connection(), context.access->game_id, ansekai::cache::Tier::Disk), key, amount,
                                              cache_write(options), entry));
        push_json(state, ansekai::core::stored_json(entry.value));

        return 1;
    }

    // The room of the code, these only exist inside a room
    ansekai::plugins::RoomLink &room_of(lua_State *state)
    {
        return *context_of(state).room;
    }

    int room_players(lua_State *state)
    {
        auto players = room_of(state).room_players();

        lua_createtable(state, static_cast<int>(players.size()), 0);

        for (std::size_t index = 0; index < players.size(); index++)
        {
            lua_pushstring(state, players[index].c_str());
            lua_rawseti(state, -2, static_cast<int>(index + 1));
        }

        return 1;
    }

    std::string message_argument(lua_State *state, int index)
    {
        json value = read_json(state, index);
        std::string text = value.dump();

        if (!ansekai::data::storable(value) || text.size() > ansekai::data::kMaxValueSize)
        {
            luaL_errorL(state, "a message is JSON of 12 KB at most");
        }

        return text;
    }

    // What a room sends in one step: each player reads it, a step that sends without end fills the memory of the writes of the server
    std::string counted_message(lua_State *state, int index, std::size_t players)
    {
        Context &context = context_of(state);
        std::string message = message_argument(state, index);

        context.room_messages += 1;
        context.room_bytes += message.size() * std::max<std::size_t>(players, 1);

        if (context.room_messages > kMaxRoomMessages || context.room_bytes > kMaxRoomBytes)
        {
            luaL_errorL(state, "a room sends %d messages and %d MB in one step at most", kMaxRoomMessages, static_cast<int>(kMaxRoomBytes >> 20));
        }

        return message;
    }

    int room_send(lua_State *state)
    {
        std::string player = text_argument(state, 1);
        std::string message = counted_message(state, 2, 1);

        lua_pushboolean(state, room_of(state).room_send(player, message) ? 1 : 0);

        return 1;
    }

    int room_broadcast(lua_State *state)
    {
        std::string message = counted_message(state, 1, room_of(state).room_players().size());

        room_of(state).room_broadcast(message);

        return 0;
    }

    int room_kick(lua_State *state)
    {
        lua_pushboolean(state, room_of(state).room_kick(text_argument(state, 1)) ? 1 : 0);

        return 1;
    }

    int room_spectate(lua_State *state)
    {
        lua_pushboolean(state, room_of(state).room_spectate(text_argument(state, 1), lua_isnoneornil(state, 2) || lua_toboolean(state, 2)) ? 1 : 0);

        return 1;
    }

    int room_time(lua_State *state)
    {
        lua_pushnumber(state, room_of(state).room_time());

        return 1;
    }

    int room_ping(lua_State *state)
    {
        auto ping = room_of(state).room_ping(text_argument(state, 1));

        ping ? lua_pushnumber(state, *ping) : lua_pushnil(state);

        return 1;
    }

    int room_close(lua_State *state)
    {
        room_of(state).room_close(lua_isnoneornil(state, 1) ? "null" : message_argument(state, 1));

        return 0;
    }

    // Rooms opened from a plugin, a loop or another room
    int rooms_create(lua_State *state, Context &context)
    {
        std::string name = text_argument(state, 1);
        json options = lua_isnoneornil(state, 2) ? json::object() : read_json(state, 2);
        ansekai::rooms::Options opening;

        if (!options.is_object())
        {
            throw ApiError("options must be a table");
        }

        if (auto lifetime = options.find("lifetime"); lifetime != options.end())
        {
            if (!lifetime->is_number_integer())
            {
                throw ApiError("invalid_lifetime");
            }

            opening.lifetime_seconds = lifetime->get<int64_t>();
        }

        if (auto data = options.find("data"); data != options.end())
        {
            opening.data = data->dump();
        }

        if (auto players = options.find("players"); players != options.end())
        {
            if (!players->is_array())
            {
                throw ApiError("players must be a list of ids");
            }

            for (const auto &player : *players)
            {
                if (!player.is_string())
                {
                    throw ApiError("players must be a list of ids");
                }

                opening.players.push_back(player.get<std::string>());
            }
        }

        opening.region = options.value("region", std::string());
        opening.give_up = context.give_up;

        auto opened = ansekai::rooms::open(ansekai::db::thread_connection(), context.access->game_id, name, opening);

        if (!opened)
        {
            throw ApiError(opened.error());
        }

        lua_pushstring(state, opened->c_str());

        return 1;
    }

    int rooms_add(lua_State *state, Context &context)
    {
        std::string room = text_argument(state, 1);
        std::string player = player_argument(state, context, 2);

        lua_pushboolean(state, ansekai::rooms::add_player(ansekai::db::thread_connection(), context.access->game_id, room, player) ? 1 : 0);

        return 1;
    }

    int rooms_close(lua_State *state, Context &context)
    {
        std::string room = text_argument(state, 1);
        std::string result = lua_isnoneornil(state, 2) ? "null" : read_json(state, 2).dump();

        lua_pushboolean(state, ansekai::rooms::close(context.access->game_id, room, "code", result) ? 1 : 0);

        return 1;
    }

    int rooms_list(lua_State *state, Context &context)
    {
        auto rooms = ansekai::rooms::open_rooms(context.access->game_id);

        lua_createtable(state, static_cast<int>(rooms.size()), 0);

        for (std::size_t index = 0; index < rooms.size(); index++)
        {
            lua_createtable(state, 0, 4);
            lua_pushstring(state, rooms[index].id.c_str());
            lua_setfield(state, -2, "id");
            lua_pushstring(state, rooms[index].template_name.c_str());
            lua_setfield(state, -2, "template");
            lua_pushinteger(state, rooms[index].players);
            lua_setfield(state, -2, "players");
            lua_pushstring(state, rooms[index].region.c_str());
            lua_setfield(state, -2, "region");
            lua_rawseti(state, -2, static_cast<int>(index + 1));
        }

        return 1;
    }

    json realtime_call(Context &context, std::string_view method, const json &params)
    {
        if (!context.realtime)
        {
            context.realtime = ansekai::players::find_access_by_id(ansekai::db::thread_connection(), context.access->game_id, "realtime");
        }

        auto answer = ansekai::realtime::server_call(*context.realtime, method, params);
        json body = json::parse(answer.body);

        if (answer.status >= 400 && body.value("error", "") != "path_not_found")
        {
            throw ApiError(body.value("error", "server_error"));
        }

        return body;
    }

    int realtime_get(lua_State *state, Context &context)
    {
        json body = realtime_call(context, "realtime.get", {{"path", text_argument(state, 1)}});

        if (body.contains("node"))
        {
            push_json(state, body["node"]["value"]);
        }
        else
        {
            lua_pushnil(state);
        }

        return 1;
    }

    int realtime_list(lua_State *state, Context &context)
    {
        json body = realtime_call(context, "realtime.list", {{"path", std::string(luaL_optstring(state, 1, ""))}});
        json values = json::object();

        for (const json &entry : body["entries"])
        {
            values[entry["path"].get<std::string>()] = entry["value"];
        }

        push_json(state, values);

        return 1;
    }

    int realtime_set(lua_State *state, Context &context)
    {
        json params = {{"path", text_argument(state, 1)}, {"value", read_json(state, 2)}};

        if (auto version = version_argument(state, 3))
        {
            params["version"] = *version;
        }

        realtime_call(context, "realtime.set", params);

        return 0;
    }

    int realtime_delete(lua_State *state, Context &context)
    {
        json body = realtime_call(context, "realtime.delete", {{"path", text_argument(state, 1)}});

        lua_pushboolean(state, body.contains("error") ? 0 : 1);

        return 1;
    }

    json storage_call(Context &context, std::string_view method, const json &params, bool missing_is_nil)
    {
        if (!context.storage)
        {
            context.storage = ansekai::players::find_access_by_id(ansekai::db::thread_connection(), context.access->game_id, "storage");
        }

        auto answer = ansekai::storage::server_call(*context.storage, method, params);
        json body = json::parse(answer.body);

        if (answer.status >= 400 && !(missing_is_nil && body.value("error", "") == "file_not_found"))
        {
            throw ApiError(body.value("error", "server_error"));
        }

        return body;
    }

    int storage_info(lua_State *state, Context &context)
    {
        json body = storage_call(context, "storage.info", {{"id", text_argument(state, 1)}}, true);

        if (body.contains("file"))
        {
            push_json(state, body["file"]);
        }
        else
        {
            lua_pushnil(state);
        }

        return 1;
    }

    int storage_list(lua_State *state, Context &context)
    {
        json params = json::object();

        if (lua_isstring(state, 1))
        {
            params["playerId"] = text_argument(state, 1);
        }

        if (lua_isstring(state, 2))
        {
            params["after"] = text_argument(state, 2);
        }

        if (lua_isstring(state, 3))
        {
            params["folder"] = text_argument(state, 3);
        }

        push_json(state, storage_call(context, "storage.list", params, false));

        return 1;
    }

    // Bytes come back as a Luau string, a string holds any bytes
    int storage_read(lua_State *state, Context &context)
    {
        json body = storage_call(context, "storage.info", {{"id", text_argument(state, 1)}}, true);

        if (!body.contains("file"))
        {
            lua_pushnil(state);
            return 1;
        }

        if (body["file"]["size"].get<int64_t>() > static_cast<int64_t>(ansekai::storage::kMaxReadSize))
        {
            throw ApiError("file_too_large");
        }

        auto file = ansekai::storage::find_file(ansekai::db::thread_connection(), body["file"]["id"].get<std::string>());
        auto bytes = file ? ansekai::storage::read_bytes(*file) : std::nullopt;

        if (!bytes)
        {
            throw ApiError("storage_failed");
        }

        lua_pushlstring(state, bytes->data(), bytes->size());

        return 1;
    }

    int storage_url(lua_State *state, Context &context)
    {
        double seconds = luaL_optnumber(state, 2, ansekai::storage::kDefaultUrlSeconds);

        // Checked before the cast, NaN or a huge number has no integer
        if (!std::isfinite(seconds) || seconds < 1 || seconds > ansekai::storage::kMaxUrlSeconds)
        {
            luaL_errorL(state, "expiresIn is between 1 second and a week");
        }

        json body = storage_call(context, "storage.url", {{"id", text_argument(state, 1)}, {"expiresIn", static_cast<int64_t>(seconds)}}, false);

        lua_pushstring(state, body["url"].get<std::string>().c_str());

        return 1;
    }

    int storage_set_access(lua_State *state, Context &context)
    {
        storage_call(context, "storage.update", {{"id", text_argument(state, 1)}, {"access", text_argument(state, 2)}}, false);

        return 0;
    }

    int storage_delete(lua_State *state, Context &context)
    {
        json body = storage_call(context, "storage.delete", {{"id", text_argument(state, 1)}}, true);

        lua_pushboolean(state, body.contains("error") ? 0 : 1);

        return 1;
    }

    // Every call into the server passes here, the time spent waiting for the database isn't the code's fault
    template <int (*Function)(lua_State *, Context &)>
    int api_call(lua_State *state)
    {
        Context &context = context_of(state);

        if (context.access == nullptr)
        {
            luaL_errorL(state, "data can only be used inside a handler");
        }

        if (++context.api_calls > context.max_api_calls)
        {
            luaL_errorL(state, "too many calls in one run");
        }

        // Nothing of this run is kept anymore, a pcall around the call that failed doesn't change that
        if (context.database_failed)
        {
            luaL_errorL(state, "the database refused a call of this run before");
        }

        std::string problem;
        int results = 0;
        Clock::time_point start = Clock::now();

        // The checks of the machine come between its instructions, a run whose time is up starts no other call
        if (start > context.give_up)
        {
            context.timed_out = true;
            luaL_errorL(state, "the plugin ran out of time");
        }

        try
        {
            if (context.before_data != nullptr && *context.before_data)
            {
                (*context.before_data)();
                context.before_data = nullptr;
            }

            results = Function(state, context);
        }
        catch (const ApiError &error)
        {
            problem = error.what();
        }
        catch (const DatabaseError &error)
        {
            // The transaction is broken now, a pcall in the code must not turn this into a success
            context.database_failed = true;
            context.waited_for_data = error.too_slow() || error.unavailable();
            context.database_problem = error.too_slow() ? std::string(kSlowDatabase) + ", another run may hold the same data" : "the database refused a call";
            problem = error.too_slow() ? kSlowDatabase : "the database refused this";
        }

        context.deadline += Clock::now() - start;
        context.waited += Clock::now() - start;

        if (!problem.empty())
        {
            luaL_errorL(state, "%s", problem.c_str());
        }

        return results;
    }

    // Did a call fail because the home of the game or its database was away or slow, that is no bug of the code
    void hear_home(Context &context, const json &answer)
    {
        std::string error = answer.is_object() && answer["error"].is_string() ? answer["error"].get<std::string>() : kNoHome;

        context.waited_for_data = context.waited_for_data || error == kNoHome || error.starts_with(kSlowDatabase) || error == "busy" || error == "database_unavailable";
    }

    // The start of a text of the code that the logs, the databases and JSON all take
    std::string readable_start(std::string_view text, std::size_t most)
    {
        return ansekai::core::start_of(ansekai::core::readable(text.substr(0, most)), most);
    }

    // The values of an answer of the home as results of the call, its error as an error of the call
    int push_answer(lua_State *state, const json &answer)
    {
        if (!answer.is_object() || answer.contains("error"))
        {
            hear_home(context_of(state), answer);
            throw ApiError(answer.is_object() && answer["error"].is_string() ? answer["error"].get<std::string>() : kNoHome);
        }

        Context &context = context_of(state);

        if (auto lines = answer.find("logs"); lines != answer.end() && lines->is_array())
        {
            for (const json &line : *lines)
            {
                if (line.is_string() && context.logs.size() < kMaxLogs && !std::ranges::contains(context.logs, line.get<std::string>()))
                {
                    context.logs.push_back(readable_start(line.get<std::string>(), kMaxLogSize));
                }
            }
        }

        int results = answer.value("n", 0);
        const json &values = answer.contains("values") && answer["values"].is_object() ? answer["values"] : json::object();

        luaL_checkstack(state, results + 3, "too many results");

        for (int index = 1; index <= results; index++)
        {
            auto value = values.find(std::to_string(index));

            if (value == values.end() || value->is_null())
            {
                lua_pushnil(state);
            }
            else
            {
                push_json(state, *value);
            }
        }

        return results;
    }

    // The data of a room on another server lives on the home of its game, the call goes there and its answer comes back as values
    // The module and the name are the upvalues of the function, each call commits on its own over there
    int home_call(lua_State *state, Context &context)
    {
        std::string module = lua_tostring(state, lua_upvalueindex(1));
        std::string name = lua_tostring(state, lua_upvalueindex(2));
        int count = lua_gettop(state);
        json arguments = json::array();
        std::size_t left = kMaxResultSize;

        for (int index = 1; index <= count; index++)
        {
            arguments.push_back(read_json(state, index, 0, left));
        }

        // In a handler that may wait, a call that needs a trip yields: the room goes on and the handler comes back with the answer
        bool later = context.yieldable == state && lua_isyieldable(state) != 0;
        auto reply = context.room->call_home(module, name, arguments, later);

        if (reply.later.valid())
        {
            // Player Data that isn't here yet: the other handlers of the room reach it after this one
            if (module == "data" && context.data_turn == nullptr)
            {
                context.data_turn = state;
            }

            context.yielded = std::move(reply.later);
            return lua_yield(state, 0);
        }

        return push_answer(state, reply.value);
    }

    void plugin_only(lua_State *state, Context &context)
    {
        if (context.loop)
        {
            luaL_errorL(state, "a loop can't use this, it only has start, tick and stop");
        }
    }

    // A loop gets each of these once, the top of the code picks them
    int add_phase(lua_State *state, const char *phase)
    {
        Context &context = context_of(state);

        if (!context.loop)
        {
            luaL_errorL(state, "only a loop has this");
        }

        luaL_checktype(state, 1, LUA_TFUNCTION);

        if (context.references.contains(phase))
        {
            luaL_errorL(state, "%s is there twice", phase);
        }

        context.references[phase] = lua_ref(state, 1);

        return 0;
    }

    int add_start(lua_State *state)
    {
        return add_phase(state, "start");
    }

    int add_tick(lua_State *state)
    {
        return add_phase(state, "tick");
    }

    int add_stop(lua_State *state)
    {
        return add_phase(state, "stop");
    }

    int add_rpc(lua_State *state)
    {
        Context &context = context_of(state);

        plugin_only(state, context);

        std::string name = text_argument(state, 1);

        luaL_checktype(state, 2, LUA_TFUNCTION);

        bool public_call = false;

        if (lua_istable(state, 3))
        {
            lua_getfield(state, 3, "public");
            public_call = lua_toboolean(state, -1) != 0;
            lua_pop(state, 1);
        }

        if (!valid_name(name))
        {
            luaL_errorL(state, "this rpc name can't be used");
        }

        if (context.inspecting && static_cast<std::size_t>(std::ranges::count(context.handlers, std::string("rpc"), &ansekai::plugins::Handler::kind)) >= kMaxRpcs)
        {
            luaL_errorL(state, "a plugin has at most %d rpcs", static_cast<int>(kMaxRpcs));
        }

        context.handlers.push_back({"rpc", name, public_call, 0});
        context.references["rpc:" + name] = lua_ref(state, 2);

        return 0;
    }

    int add_hook(lua_State *state)
    {
        Context &context = context_of(state);

        // A room hears its players, each of these once
        if (context.room != nullptr)
        {
            std::string event = text_argument(state, 1);

            luaL_checktype(state, 2, LUA_TFUNCTION);

            if (event != "join" && event != "leave" && event != "message" && event != "cheat")
            {
                luaL_errorL(state, "a room hears join, leave, message and cheat");
            }

            if (context.references.contains(event))
            {
                luaL_errorL(state, "%s is there twice", event.c_str());
            }

            context.references[event] = lua_ref(state, 2);

            return 0;
        }

        plugin_only(state, context);

        std::string name = text_argument(state, 1);

        luaL_checktype(state, 2, LUA_TFUNCTION);

        bool known = false;

        for (std::string_view hook : kHooks)
        {
            known = known || hook == name;
        }

        if (!known)
        {
            luaL_errorL(state, "there is no hook with this name");
        }

        context.handlers.push_back({"hook", name, false, 0});
        context.references["hook:" + name] = lua_ref(state, 2);

        return 0;
    }

    int add_job(lua_State *state)
    {
        Context &context = context_of(state);

        plugin_only(state, context);

        std::string name = text_argument(state, 1);
        double seconds = luaL_checknumber(state, 2);

        luaL_checktype(state, 3, LUA_TFUNCTION);

        if (!valid_name(name))
        {
            luaL_errorL(state, "this job name can't be used");
        }

        if (seconds < kMinEverySeconds || seconds > kMaxEverySeconds)
        {
            luaL_errorL(state, "a job runs every 60 seconds at most and every 30 days at least");
        }

        if (static_cast<std::size_t>(std::ranges::count(context.handlers, std::string("job"), &ansekai::plugins::Handler::kind)) >= kMaxJobs)
        {
            luaL_errorL(state, "a plugin has at most %d jobs", static_cast<int>(kMaxJobs));
        }

        context.handlers.push_back({"job", name, false, static_cast<int>(seconds)});
        context.references["job:" + name] = lua_ref(state, 3);

        return 0;
    }

    int stop_with(lua_State *state)
    {
        Context &context = context_of(state);
        std::string code = text_argument(state, 1);

        if (!valid_code(code))
        {
            luaL_errorL(state, "a fail code uses small letters, digits and _");
        }

        context.failure = code;
        luaL_errorL(state, "fail: %s", code.c_str());
    }

    int write_log(lua_State *state)
    {
        Context &context = context_of(state);
        std::string line;

        if (context.logs.size() >= kMaxLogs)
        {
            return 0;
        }

        // The line stops at its size: Luau holds a big text once for every copy of it, joining all of them here is outside its limits
        for (int index = 1; index <= lua_gettop(state) && line.size() < kMaxLogSize; index++)
        {
            std::size_t size = 0;
            const char *text = luaL_tolstring(state, index, &size);

            if (index > 1)
            {
                line += ' ';
            }

            line.append(text, std::min(size, kMaxLogSize - std::min(line.size(), kMaxLogSize)));
            lua_pop(state, 1);
        }

        context.logs.push_back(readable_start(line, kMaxLogSize));

        return 0;
    }

    void add_function(lua_State *state, const char *name, lua_CFunction function)
    {
        lua_pushcfunction(state, function, name);
        lua_setfield(state, -2, name);
    }

    // A function of the data of a game, a room on another server sends it to the home
    void add_api(lua_State *state, Context &context, const char *module, const char *name, lua_CFunction function)
    {
        if (context.room == nullptr || !context.room->remote())
        {
            add_function(state, name, function);
            return;
        }

        lua_pushstring(state, module);
        lua_pushstring(state, name);
        lua_pushcclosure(state, api_call<home_call>, name, 2);
        lua_setfield(state, -2, name);
    }

    // Another handler of the room waits for Player Data: this one waits until it ended, so a read and a write it made in between
    // can't miss what this one writes; only the handler of the step may wait, code of its own coroutines goes on
    int data_busy(lua_State *state)
    {
        Context &context = context_of(state);

        lua_pushboolean(state, context.data_turn != nullptr && context.data_turn != state && context.yieldable == state && lua_isyieldable(state) != 0);

        return 1;
    }

    // Each call on Player Data of a room on another server waits for its turn first, the table is on the top of the stack
    void wrap_data_calls(lua_State *state)
    {
        static const std::string bytecode = ansekai::plugins::compile(kTurnWrapper).bytecode;

        for (const char *name : {"get", "list", "set", "delete", "increment"})
        {
            luau_load(state, "=turn", bytecode.data(), bytecode.size(), 0);
            lua_getfield(state, -2, name);
            lua_pushcfunction(state, data_busy, "busy");
            lua_pushlightuserdata(state, const_cast<char *>(&kTurnMarker));
            lua_call(state, 3, 1);
            lua_setfield(state, -2, name);
        }
    }

    // Closes the machine at the end of a scope, whatever the code did
    struct Machine
    {
        lua_State *state = nullptr;

        Machine() = default;

        explicit Machine(lua_State *opened) : state(opened)
        {
        }

        ~Machine()
        {
            if (state != nullptr)
            {
                lua_close(state);
            }
        }

        Machine(Machine &&other) noexcept : state(std::exchange(other.state, nullptr))
        {
        }

        Machine &operator=(Machine &&other) noexcept
        {
            std::swap(state, other.state);

            return *this;
        }
    };

    // What the code threw. It takes no memory of the machine: that can be full, and here nothing would catch the error of it
    std::string error_text(lua_State *state)
    {
        if (lua_type(state, -1) == LUA_TNUMBER)
        {
            return std::format("{}", lua_tonumber(state, -1));
        }

        if (lua_type(state, -1) != LUA_TSTRING)
        {
            return "the code failed";
        }

        std::size_t size = 0;
        const char *text = lua_tolstring(state, -1, &size);
        std::string said = readable_start({text, size}, kMaxErrorSize);

        // Whoever reads an error takes an empty one for none
        return said.empty() ? "the code failed" : said;
    }

    // Open a machine with the libraries that can't reach outside of it, then lock everything the code could change for later code
    Machine open_machine(Context &context)
    {
        Machine machine(lua_newstate(allocate, &context));
        lua_State *state = machine.state;

        if (state == nullptr)
        {
            throw std::bad_alloc();
        }

        lua_callbacks(state)->userdata = &context;

        luaL_openlibs(state);

        lua_pushnil(state);
        lua_setglobal(state, "debug");

        lua_pushcfunction(state, write_log, "print");
        lua_setglobal(state, "print");

        lua_createtable(state, 0, 12);
        add_function(state, "rpc", add_rpc);
        add_function(state, "on", add_hook);
        add_function(state, "every", add_job);
        add_function(state, "start", add_start);
        add_function(state, "tick", add_tick);
        add_function(state, "stop", add_stop);
        add_function(state, "fail", stop_with);
        add_function(state, "log", write_log);

        lua_createtable(state, 0, 5);
        add_api(state, context, "data", "get", api_call<data_get>);
        add_api(state, context, "data", "list", api_call<data_list>);
        add_api(state, context, "data", "set", api_call<data_set>);
        add_api(state, context, "data", "delete", api_call<data_delete>);
        add_api(state, context, "data", "increment", api_call<data_increment>);

        if (context.room != nullptr && context.room->remote())
        {
            wrap_data_calls(state);
        }

        lua_setreadonly(state, -1, 1); // The sandbox only locks the first level
        lua_setfield(state, -2, "data");

        lua_createtable(state, 0, 4);
        add_api(state, context, "realtime", "get", api_call<realtime_get>);
        add_api(state, context, "realtime", "list", api_call<realtime_list>);
        add_api(state, context, "realtime", "set", api_call<realtime_set>);
        add_api(state, context, "realtime", "delete", api_call<realtime_delete>);
        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "realtime");

        lua_createtable(state, 0, 6);
        add_api(state, context, "storage", "info", api_call<storage_info>);
        add_api(state, context, "storage", "list", api_call<storage_list>);
        add_api(state, context, "storage", "read", api_call<storage_read>);
        add_api(state, context, "storage", "url", api_call<storage_url>);
        add_api(state, context, "storage", "setAccess", api_call<storage_set_access>);
        add_api(state, context, "storage", "delete", api_call<storage_delete>);
        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "storage");

        context.physics->lua_memory = &context.memory;
        context.physics->max_memory = &context.max_memory;
        context.physics->code_end = &context.deadline;
        context.physics->run_end = &context.give_up;
        ansekai::plugins::physics::open(state, *context.physics);
        lua_setfield(state, -2, "physics");
        ansekai::plugins::physics::open_2d(state, *context.physics);
        lua_setfield(state, -2, "physics2d");

        lua_createtable(state, 0, 4);
        add_api(state, context, "cache", "get", api_call<cache_get>);
        add_api(state, context, "cache", "set", api_call<cache_set>);
        add_api(state, context, "cache", "delete", api_call<cache_delete>);
        add_api(state, context, "cache", "increment", api_call<cache_increment>);
        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "cache");

        lua_createtable(state, 0, 1);
        add_api(state, context, "mail", "send", api_call<mail_send>);
        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "mail");

        lua_createtable(state, 0, 4);
        add_api(state, context, "rooms", "create", api_call<rooms_create>);
        add_api(state, context, "rooms", "add", api_call<rooms_add>);
        add_api(state, context, "rooms", "close", api_call<rooms_close>);
        add_api(state, context, "rooms", "list", api_call<rooms_list>);
        lua_setreadonly(state, -1, 1);
        lua_setfield(state, -2, "rooms");

        // Only the code of a room has its room
        if (context.room != nullptr)
        {
            lua_createtable(state, 0, 12);
            lua_pushstring(state, context.room->room_id().c_str());
            lua_setfield(state, -2, "id");
            push_json(state, ansekai::core::parse_json(context.room->room_data()));
            lua_setfield(state, -2, "data");
            add_function(state, "players", room_players);
            add_function(state, "send", room_send);
            add_function(state, "broadcast", room_broadcast);
            add_function(state, "kick", room_kick);
            add_function(state, "spectate", room_spectate);
            add_function(state, "close", room_close);
            add_function(state, "time", room_time);
            add_function(state, "ping", room_ping);

            if (context.room->room_state() != nullptr)
            {
                ansekai::plugins::replica::open(state, *context.room);
                lua_setfield(state, -2, "state");
            }

            if (context.room->room_world() != nullptr)
            {
                ansekai::plugins::physics::open_room_world(state, *context.room);
                lua_setfield(state, -2, "world");
            }

            ansekai::plugins::physics::open_room_sync(state, *context.room);
            lua_setfield(state, -2, "sync");

            lua_setreadonly(state, -1, 1);
            lua_setfield(state, -2, "room");

            if (context.room->room_history() != nullptr)
            {
                ansekai::plugins::history::open(state, *context.room);
                lua_setfield(state, -2, "history");
            }
        }

        lua_setglobal(state, "ansekai");

        luaL_sandbox(state);

        lua_callbacks(state)->interrupt = interrupt;

        return machine;
    }

    // Load the code in a thread with its own globals, and run its top
    lua_State *load_code(lua_State *state, Context &context, const std::string &name, const std::string &bytecode, std::string &error)
    {
        std::string chunk = "=" + name;

        Clock::time_point start = Clock::now();

        context.deadline = start + kMaxCodeTime * kSlowdown;
        context.give_up = start + kMaxTotalTime * kSlowdown;

        // Loading takes memory of the machine before any code runs that could catch the error
        try
        {
            lua_State *thread = lua_newthread(state);

            luaL_sandboxthread(thread);

            if (luau_load(thread, chunk.c_str(), bytecode.data(), bytecode.size(), 0) == 0 && lua_pcall(thread, 0, 0, 0) == LUA_OK)
            {
                return thread;
            }

            error = error_text(thread);
        }
        catch (const std::exception &)
        {
            error = "the code needs more memory than it has";
        }

        return nullptr;
    }
} // namespace

namespace
{
    // A handler of a room on another server that waits for its home, the room goes on without it
    struct WaitingHandler
    {
        int reference = 0; // Keeps the coroutine alive
        lua_State *coroutine = nullptr;
        std::shared_future<json> answer;
        int api_calls = 0; // A handler has its calls, however many steps it takes
    };

    struct LoopMachineState
    {
    ansekai::players::GameAccess access;
    std::string name;
    Context context;
    Machine machine; // Closed before the context it writes to goes
    lua_State *thread = nullptr;
    std::string error;
    std::vector<WaitingHandler> waiting;
    std::deque<WaitingHandler> turn_waiting; // Handlers that wait for the turn on Player Data, in the order they came
    };
} // namespace

struct ansekai::plugins::LoopMachine::State : LoopMachineState
{
};

LoopMachine::LoopMachine(ansekai::players::GameAccess access, std::string name, const std::string &bytecode, RoomLink *room) : state_(std::make_unique<State>())
{
    state_->access = std::move(access);
    state_->name = std::move(name);
    state_->context.physics->game = state_->access.game_id;
    state_->context.loop = true;
    state_->context.room = room;
    state_->context.max_memory = kMaxLoopMemory;
    state_->context.max_api_calls = kMaxLoopApiCalls;

    if (ansekai::core::crashes::resting(state_->access.game_id, state_->access.account))
    {
        state_->error = ansekai::core::crashes::kRests;
        return;
    }

    ansekai::core::crashes::Running running(state_->access.game_id, state_->access.account);

    state_->machine = open_machine(state_->context);
    state_->thread = load_code(state_->machine.state, state_->context, state_->name, bytecode, state_->error);

    if (state_->context.timed_out)
    {
        state_->error = "the top of the code ran out of time";
    }
    else if (state_->error.empty() && room == nullptr && !has("tick"))
    {
        state_->error = "a loop needs ansekai.tick(function(ctx, seconds) ... end)";
    }
}

/**
 * Destructor
 */
LoopMachine::~LoopMachine()
{
    // What the code broke in its worlds or in its memory may show only when they are freed
    ansekai::core::crashes::Running running(state_->access.game_id, state_->access.account);

    state_.reset();
}

/**
 * Get what went wrong while loading
 */
const std::string &LoopMachine::error() const
{
    return state_->error;
}

/**
 * Does the code offer this phase
 */
bool LoopMachine::has(const std::string &phase) const
{
    return state_->context.references.contains(phase);
}

/**
 * Get the bytes that the machine holds now
 */
std::size_t LoopMachine::memory() const
{
    return state_->context.memory + static_cast<std::size_t>(std::max<int64_t>(state_->context.physics->bytes, 0));
}

/**
 * Do handlers wait for the home
 */
bool LoopMachine::waiting() const
{
    return !state_->waiting.empty() || !state_->turn_waiting.empty();
}

/**
 * Run a step
 */
TickResult LoopMachine::step(const Tick &tick)
{
    Context &context = state_->context;
    TickResult result;
    long long cpu_start = ansekai::usage::cpu::thread_micros();

    auto handler = context.references.find(tick.phase);

    bool offered = handler != context.references.end();

    if (!offered && !waiting())
    {
        result.outcome = Outcome::Done;
        return result;
    }

    ansekai::core::crashes::Running running(state_->access.game_id, state_->access.account);
    lua_State *thread = state_->thread;

    // The top of this code failed, there is nothing to run
    if (thread == nullptr)
    {
        result.error = state_->error;
        return result;
    }

    Clock::time_point start = Clock::now();

    context.access = &state_->access;
    context.before_data = &tick.before_data;
    context.deadline = start + tick.budget * kSlowdown;
    context.give_up = start + (last_word(tick.phase) ? kLastWordTime : kMaxLoopTotalTime) * kSlowdown;
    context.waited = Clock::duration::zero();
    context.timed_out = false;
    context.database_failed = false;
    context.waited_for_data = false;
    context.api_calls = 0;
    context.room_messages = 0;
    context.room_bytes = 0;
    context.failure.reset();
    context.logs.clear();

    // The arguments of the handler on the stack of a thread, its count comes back
    auto push_arguments = [&](lua_State *target)
    {
        lua_getref(target, handler->second);

        lua_createtable(target, 0, 3);
        lua_pushstring(target, context.room != nullptr ? context.room->room_id().c_str() : state_->name.c_str());
        lua_setfield(target, -2, context.room != nullptr ? "room" : "loop");
        lua_pushnumber(target, static_cast<double>(tick.count));
        lua_setfield(target, -2, "tick");
        lua_pushinteger(target, tick.rate);
        lua_setfield(target, -2, "rate");

        // A player event gives the player, a message gives what it sent too and a cheat its report
        if (tick.phase == "join" || tick.phase == "leave" || tick.phase == "message" || tick.phase == "cheat")
        {
            lua_pushstring(target, tick.player.c_str());

            if (tick.phase == "message" || tick.phase == "cheat")
            {
                push_json(target, ansekai::core::parse_json(tick.message));
                return 3;
            }

            return 2;
        }

        lua_pushnumber(target, tick.seconds);

        return 2;
    };

    int status = LUA_OK;
    std::string failed;

    // The first error of the step is the one it reports
    auto settle = [&](lua_State *coroutine, int resumed, int reference)
    {
        if (resumed == LUA_YIELD && context.yielded.valid())
        {
            state_->waiting.push_back({reference, coroutine, std::move(context.yielded), context.api_calls});
            context.yielded = {};
            return;
        }

        if (resumed == LUA_YIELD && lua_touserdata(coroutine, -1) == &kTurnMarker)
        {
            lua_pop(coroutine, 1);
            state_->turn_waiting.push_back({reference, coroutine, {}, context.api_calls});
            return;
        }

        if (resumed == LUA_YIELD)
        {
            resumed = LUA_ERRRUN;
            lua_pushstring(coroutine, "a handler can't yield, only the calls of the server wait");
        }

        // A handler that ended gives up its turn on Player Data
        if (context.data_turn == coroutine)
        {
            context.data_turn = nullptr;
        }

        if (resumed != LUA_OK && status == LUA_OK)
        {
            status = resumed;
            failed = error_text(coroutine);
        }

        lua_unref(thread, reference);
    };

    // Goes on with a handler. What it is given takes memory of the machine, without any left the handler ends and the ones after it still get their turn
    auto resume = [&](lua_State *coroutine, int reference, auto &&run)
    {
        int resumed = LUA_OK;

        try
        {
            resumed = run();
        }
        catch (const std::exception &error)
        {
            context.yielded = {};
            context.data_turn = context.data_turn == coroutine ? nullptr : context.data_turn;

            if (status == LUA_OK)
            {
                status = LUA_ERRRUN;
                failed = error.what();
            }

            lua_unref(thread, reference);
            return;
        }

        settle(coroutine, resumed, reference);
    };

    try
    {
        lua_settop(thread, 0);

        if (context.room != nullptr && context.room->remote())
        {
            // Handlers that waited for the home go on first, with its answer or its error where they stopped
            std::vector<WaitingHandler> ready;

            std::erase_if(state_->waiting, [&ready](WaitingHandler &waiting)
            {
                if (waiting.answer.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                {
                    return false;
                }

                ready.push_back(std::move(waiting));
                return true;
            });

            for (WaitingHandler &waiting : ready)
            {
                context.yieldable = waiting.coroutine;
                context.api_calls = waiting.api_calls;

                resume(waiting.coroutine, waiting.reference, [&]
                {
                    json answer = waiting.answer.get();

                    if (!answer.is_object() || answer.contains("error"))
                    {
                        hear_home(context, answer);
                        lua_pushstring(waiting.coroutine, answer.is_object() && answer["error"].is_string() ? answer["error"].get<std::string>().c_str() : kNoHome);
                        return lua_resumeerror(waiting.coroutine, thread);
                    }

                    return lua_resume(waiting.coroutine, thread, push_answer(waiting.coroutine, answer));
                });
            }

            // With the turn free, the handlers that waited for it go on in their order; the first that waits again takes it
            // A few in each step, a step that runs all the ticks that piled up would be late itself
            for (int resumed = 0; resumed < kTurnsInStep && context.data_turn == nullptr && !state_->turn_waiting.empty(); resumed++)
            {
                WaitingHandler waiting = std::move(state_->turn_waiting.front());

                state_->turn_waiting.pop_front();
                context.yieldable = waiting.coroutine;
                context.api_calls = waiting.api_calls;
                resume(waiting.coroutine, waiting.reference, [&] { return lua_resume(waiting.coroutine, thread, 0); });
            }

            // The handler of this step in a coroutine of its own, so a call that needs a trip can wait without the room
            if (offered)
            {
                lua_State *coroutine = lua_newthread(thread);
                int reference = lua_ref(thread, -1);

                lua_pop(thread, 1);
                context.api_calls = 0;
                context.yieldable = state_->waiting.size() < kMaxWaitingHandlers ? coroutine : nullptr;
                resume(coroutine, reference, [&] { return lua_resume(coroutine, thread, push_arguments(coroutine)); });
            }

            context.yieldable = nullptr;
        }
        else
        {
            status = lua_pcall(thread, push_arguments(thread), 0, 0);

            if (status != LUA_OK)
            {
                failed = error_text(thread);
            }
        }

        if (context.failure)
        {
            result.outcome = Outcome::Failed;
            result.code = *context.failure;
        }
        else if (context.timed_out)
        {
            // How long it ran against what it had, a step that is a little over reads differently from one stuck in a loop
            double spent = std::chrono::duration<double, std::milli>(Clock::now() - start - context.waited).count();
            double budget = std::chrono::duration<double, std::milli>(tick.budget).count();

            // Its own time was enough, the waits took the rest
            result.waited_for_data = spent <= budget * kSlowdown;
            result.outcome = Outcome::TimedOut;
            result.error = result.waited_for_data ? std::format("the {} waited too long: {:.0f} ms for its data", tick.phase, std::chrono::duration<double, std::milli>(context.waited).count())
                                                  : std::format("the {} ran out of time: it ran {:.1f} ms of its {:.1f} ms", tick.phase, spent, budget);
        }
        else if (context.database_failed)
        {
            result.error = context.database_problem;
            result.waited_for_data = context.waited_for_data;
        }
        else if (status == LUA_ERRMEM)
        {
            result.outcome = Outcome::OutOfMemory;
            result.error = "the loop ran out of memory";
        }
        else if (status != LUA_OK)
        {
            result.error = failed;
            result.waited_for_data = context.waited_for_data; // The home of the game was away, a room on another server hears that as an error of its call
        }
        else
        {
            result.outcome = Outcome::Done;
        }
    }
    catch (const std::bad_alloc &)
    {
        result.outcome = Outcome::OutOfMemory;
        result.error = "the loop ran out of memory";
    }
    catch (const std::exception &error)
    {
        result.error = error.what();
    }

    context.access = nullptr;
    context.before_data = nullptr;

    result.micros = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start - context.waited).count();
    result.cpu_micros = ansekai::usage::cpu::thread_micros() - cpu_start;
    result.logs = std::move(context.logs);

    return result;
}

/**
 * How long the statements of a run and of a step may take
 */
ansekai::db::Limits ansekai::plugins::run_limits()
{
    return {kRunStatement * kSlowdown, kRowWait * kSlowdown};
}

ansekai::db::Limits ansekai::plugins::step_limits(const std::string &phase)
{
    return last_word(phase) ? db::Limits{kLastWordWait * kSlowdown, kLastWordWait * kSlowdown} : db::Limits{kStepStatement * kSlowdown, kRowWait * kSlowdown};
}

ansekai::db::Limits ansekai::plugins::write_limits()
{
    return {kWriteWait * kSlowdown, kWriteWait * kSlowdown};
}

/**
 * Turn source into bytecode
 */
Compiled ansekai::plugins::compile(const std::string &source)
{
    std::string bytecode = Luau::compile(source);

    // The first byte of a failure is zero and the rest is the message
    if (!bytecode.empty() && bytecode.front() == 0)
    {
        return {"", bytecode.substr(1)};
    }

    return {std::move(bytecode), ""};
}

/**
 * Run the top of the code to learn what it offers
 */
Inspection ansekai::plugins::inspect(const std::string &name, const std::string &bytecode, const std::string &game_id, const std::string &account)
{
    Inspection result;

    if (ansekai::core::crashes::resting(game_id, account))
    {
        result.error = ansekai::core::crashes::kRests;
        return result;
    }

    ansekai::core::crashes::Running running(game_id, account);
    Context context;
    Machine machine = open_machine(context);

    context.inspecting = true;

    // The top of the code may make worlds, they count for the game like in any run
    context.physics->game = game_id;
    load_code(machine.state, context, name, bytecode, result.error);

    if (context.timed_out)
    {
        result.error = "the top of the code ran out of time";
    }

    if (context.memory >= kMaxMemory)
    {
        result.error = "the top of the code ran out of memory";
    }

    std::set<std::string> names;

    for (const Handler &handler : context.handlers)
    {
        if (!names.insert(handler.kind + ":" + handler.name).second)
        {
            result.error = handler.name + " is there twice";
        }
    }

    result.handlers = std::move(context.handlers);

    return result;
}

/**
 * Run a handler in a fresh machine
 */
RunResult ansekai::plugins::run(const Run &request)
{
    RunResult result;

    if (ansekai::core::crashes::resting(request.access.game_id, request.access.account))
    {
        result.outcome = Outcome::Crashed;
        result.error = ansekai::core::crashes::kRests;
        return result;
    }

    ansekai::core::crashes::Running running(request.access.game_id, request.access.account);
    Context context;

    // The 2D worlds of the top of the code count for the game too
    context.physics->game = request.access.game_id;
    Clock::time_point start = Clock::now();
    long long cpu_start = ansekai::usage::cpu::thread_micros();

    try
    {
        Machine machine = open_machine(context);
        std::string error;
        lua_State *thread = load_code(machine.state, context, request.plugin, request.bytecode, error);

        auto finish = [&](Outcome outcome, std::string message)
        {
            result.outcome = outcome;
            result.error = std::move(message);
        };

        if (thread == nullptr)
        {
            finish(context.timed_out ? Outcome::TimedOut : Outcome::Crashed, error);
        }
        else if (auto handler = context.references.find(request.kind + ":" + request.name); handler == context.references.end())
        {
            finish(Outcome::Crashed, "the code doesn't offer " + request.name);
        }
        else
        {
            context.access = &request.access;

            lua_getref(thread, handler->second);

            lua_createtable(thread, 0, 2);

            if (request.player_id)
            {
                lua_pushlstring(thread, request.player_id->data(), request.player_id->size());
                lua_setfield(thread, -2, "player");
            }

            lua_pushstring(thread, request.plugin.c_str());
            lua_setfield(thread, -2, "plugin");

            push_json(thread, request.params);

            int status = lua_pcall(thread, 2, 1, 0);

            // These come first, a pcall inside the code can't turn them into a success
            if (context.failure)
            {
                result.outcome = Outcome::Failed;
                result.code = *context.failure;
            }
            else if (context.timed_out)
            {
                finish(Outcome::TimedOut, "the plugin ran out of time");
            }
            else if (context.database_failed)
            {
                finish(Outcome::Crashed, context.database_problem);
            }
            else if (status == LUA_ERRMEM)
            {
                finish(Outcome::OutOfMemory, "the plugin ran out of memory");
            }
            else if (status != LUA_OK)
            {
                finish(Outcome::Crashed, error_text(thread));
            }
            else
            {
                result.value = read_json(thread, -1);

                if (result.value.dump().size() > kMaxResultSize)
                {
                    finish(Outcome::Crashed, "the result is too large");
                    result.value = nullptr;
                }
                else
                {
                    result.outcome = Outcome::Done;
                }
            }
        }
    }
    catch (const std::bad_alloc &)
    {
        result.outcome = Outcome::OutOfMemory;
        result.error = "the plugin ran out of memory";
    }
    catch (const std::exception &error)
    {
        result.outcome = context.timed_out ? Outcome::TimedOut : Outcome::Crashed;
        result.error = context.timed_out ? "the plugin ran out of time" : error.what();
    }

    result.micros = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start - context.waited).count();
    result.cpu_micros = ansekai::usage::cpu::thread_micros() - cpu_start;

    // The machine is gone, but the peak it reached stays for the bill
    auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();

    result.byte_seconds = static_cast<int64_t>(static_cast<double>(context.peak) * static_cast<double>(took) / 1000000.0);
    result.logs = std::move(context.logs);

    return result;
}
