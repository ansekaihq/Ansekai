#include "ansekai/plugins/replica.hpp"

#include "ansekai/plugins/vm.hpp"
#include "ansekai/wire/wire.hpp"

#include <lua.h>
#include <lualib.h>

#include <nlohmann/json.hpp>

#include <algorithm>

/**
 * Usings
 */
using ansekai::plugins::RoomLink;
using ansekai::plugins::replica::Replica;
using ansekai::plugins::replica::Viewer;
using ansekai::wire::Reader;
using ansekai::wire::Tag;
using ansekai::wire::Writer;
using json = nlohmann::json;

/**
 * Write a value
 */
bool Replica::set(const std::string &key, std::string value)
{
    auto found = entries_.find(key);

    if (found == entries_.end())
    {
        if (entries_.size() >= kMaxKeys || bytes_ + key.size() + value.size() > kMaxBytes)
        {
            return false;
        }

        bytes_ += key.size() + value.size();
        entries_.emplace(key, Entry{next_id_++, seq_ + 1, std::move(value)});
        dirty_ = true;

        return true;
    }

    // The same value again changes nothing, the players don't get it again
    if (found->second.value == value)
    {
        return true;
    }

    if (bytes_ - found->second.value.size() + value.size() > kMaxBytes)
    {
        return false;
    }

    bytes_ = bytes_ - found->second.value.size() + value.size();
    found->second.value = std::move(value);
    found->second.seq = seq_ + 1;
    dirty_ = true;

    return true;
}

const std::string *Replica::get(const std::string &key) const
{
    auto found = entries_.find(key);

    return found != entries_.end() ? &found->second.value : nullptr;
}

bool Replica::remove(const std::string &key)
{
    auto found = entries_.find(key);

    if (found == entries_.end())
    {
        return false;
    }

    bytes_ -= key.size() + found->second.value.size();
    removed_.push_back({seq_ + 1, found->second.id, key});
    entries_.erase(found);
    dirty_ = true;

    return true;
}

std::vector<std::string> Replica::keys(std::string_view prefix) const
{
    std::vector<std::string> found;

    for (const auto &[key, entry] : entries_)
    {
        if (key.starts_with(prefix))
        {
            found.push_back(key);
        }
    }

    std::ranges::sort(found);

    return found;
}

/**
 * Close the writes into a change
 */
uint32_t Replica::flush()
{
    if (dirty_)
    {
        dirty_ = false;
        seq_++;

        while (!removed_.empty() && removed_.front().seq + kKeptRemovals < seq_)
        {
            removed_.pop_front();
        }
    }

    return seq_;
}

/**
 * What a player is missing
 */
std::string Replica::delta(Viewer &viewer, double time, bool binary) const
{
    if (viewer.base == seq_)
    {
        return "";
    }

    // A player that is too far behind can't learn what was removed anymore, it takes the whole state
    bool full = viewer.base == 0 || viewer.base + kKeptRemovals < seq_;
    std::vector<const std::pair<const std::string, Entry> *> changes;
    std::vector<const Removal *> removals;

    for (const auto &entry : entries_)
    {
        if (entry.second.seq <= seq_ && (full || entry.second.seq > viewer.base))
        {
            changes.push_back(&entry);
        }
    }

    if (!full)
    {
        for (const Removal &removal : removed_)
        {
            if (removal.seq > viewer.base && removal.seq <= seq_ && (!binary || viewer.known.contains(removal.id)))
            {
                removals.push_back(&removal);
            }
        }
    }

    if (!binary)
    {
        json set = json::object();
        json removed = json::array();

        for (const auto *change : changes)
        {
            set[change->first] = ansekai::wire::to_json(change->second.value);
        }

        for (const Removal *removal : removals)
        {
            removed.push_back(removal->key);
        }

        viewer.base = seq_;

        return json{{"event", "room.state"}, {"seq", seq_}, {"full", full}, {"time", time}, {"set", set}, {"removed", removed}}.dump();
    }

    // A key goes with its number the first time, after that only the number
    std::vector<uint32_t> defined;

    for (const auto *change : changes)
    {
        if (full || !viewer.known.contains(change->second.id))
        {
            defined.push_back(change->second.id);
        }
    }

    Writer writer;

    writer.byte(kState);
    writer.varint(seq_);
    writer.byte(full ? 1 : 0);
    writer.f64(time);
    writer.varint(defined.size());

    for (const auto *change : changes)
    {
        if (full || !viewer.known.contains(change->second.id))
        {
            writer.varint(change->second.id);
            writer.text(change->first);
        }
    }

    writer.varint(changes.size());

    for (const auto *change : changes)
    {
        writer.varint(change->second.id);
        writer.raw(change->second.value);
    }

    writer.varint(removals.size());

    for (const Removal *removal : removals)
    {
        writer.varint(removal->id);
    }

    if (viewer.reliable)
    {
        if (full)
        {
            viewer.known.clear();
        }

        viewer.known.insert(defined.begin(), defined.end());

        for (const Removal *removal : removals)
        {
            viewer.known.erase(removal->id);
        }

        viewer.base = seq_;
    }
    else
    {
        // A full change starts the numbers over, the zero in front says so when it is acked
        if (full)
        {
            defined.insert(defined.begin(), 0);
        }

        viewer.defined[seq_] = std::move(defined);

        while (viewer.defined.size() > kKeptRemovals)
        {
            viewer.defined.erase(viewer.defined.begin());
        }
    }

    return writer.take();
}

/**
 * An unreliable player has a change now
 */
void Replica::ack(Viewer &viewer, uint32_t seq) const
{
    if (viewer.reliable || seq <= viewer.base || seq > seq_)
    {
        return;
    }

    viewer.base = seq;

    for (auto entry = viewer.defined.begin(); entry != viewer.defined.end() && entry->first <= seq;)
    {
        auto ids = entry->second.begin();

        if (ids != entry->second.end() && *ids == 0)
        {
            viewer.known.clear();
            ++ids;
        }

        viewer.known.insert(ids, entry->second.end());
        entry = viewer.defined.erase(entry);
    }
}

namespace
{
    Replica &replica_of(lua_State *state)
    {
        return *static_cast<RoomLink *>(lua_touserdata(state, lua_upvalueindex(1)))->room_state();
    }

    std::string read_key(lua_State *state, int index)
    {
        std::size_t length = 0;
        const char *text = luaL_checklstring(state, index, &length);

        if (length == 0 || length > ansekai::plugins::replica::kMaxKeySize)
        {
            luaL_errorL(state, "a key of the state is text of 1 to %d characters", static_cast<int>(ansekai::plugins::replica::kMaxKeySize));
        }

        // Clients get the keys as text, one cut in the middle of a letter is none
        if (!ansekai::wire::utf8({text, length}))
        {
            luaL_errorL(state, "a key of the state is UTF-8");
        }

        return {text, length};
    }

    // A table whose keys are 1 to its length is a list, anything else has to have text keys
    bool is_list(lua_State *state, int index, int &length)
    {
        length = lua_objlen(state, index);

        int count = 0;

        lua_pushnil(state);

        while (lua_next(state, index) != 0)
        {
            count++;
            lua_pop(state, 1);
        }

        return count == length;
    }

    void write_value(lua_State *state, int index, Writer &writer, int depth)
    {
        index = lua_absindex(state, index);

        if (depth > ansekai::wire::kMaxDepth)
        {
            luaL_errorL(state, "a value of the state goes %d tables deep at most", ansekai::wire::kMaxDepth);
        }

        // A table can hold the same table many times and each one is written again, so the size is checked on the way and not only after
        if (writer.bytes().size() > ansekai::plugins::replica::kMaxValueSize)
        {
            luaL_errorL(state, "a value of the state is %d KB at most", static_cast<int>(ansekai::plugins::replica::kMaxValueSize / 1024));
        }

        // Each table deeper holds a key and a value on the stack, which Luau only checks in a debug build
        luaL_checkstack(state, 3, "a value of the state goes too deep");

        switch (lua_type(state, index))
        {
            case LUA_TNIL:
                writer.nil();
                return;
            case LUA_TBOOLEAN:
                writer.boolean(lua_toboolean(state, index) != 0);
                return;
            case LUA_TNUMBER:
                writer.number(lua_tonumber(state, index));
                return;
            case LUA_TSTRING:
            {
                std::size_t length = 0;
                const char *text = lua_tolstring(state, index, &length);

                writer.string({text, length});
                return;
            }
            case LUA_TVECTOR:
            {
                const float *vector = lua_tovector(state, index);

                writer.vector(vector[0], vector[1], vector[2]);
                return;
            }
            case LUA_TTABLE:
            {
                int length = 0;

                if (is_list(state, index, length) && length > 0)
                {
                    writer.list(static_cast<std::size_t>(length));

                    for (int item = 1; item <= length; item++)
                    {
                        lua_rawgeti(state, index, item);
                        write_value(state, -1, writer, depth + 1);
                        lua_pop(state, 1);
                    }

                    return;
                }

                std::vector<std::string> names;

                lua_pushnil(state);

                while (lua_next(state, index) != 0)
                {
                    if (lua_type(state, -2) != LUA_TSTRING)
                    {
                        luaL_errorL(state, "a table of the state is a list or has text keys");
                    }

                    names.emplace_back(lua_tostring(state, -2));
                    lua_pop(state, 1);
                }

                // The same table gives the same bytes, so writing it again changes nothing
                std::ranges::sort(names);
                writer.map(names.size());

                for (const std::string &name : names)
                {
                    writer.text(name);
                    lua_getfield(state, index, name.c_str());
                    write_value(state, -1, writer, depth + 1);
                    lua_pop(state, 1);
                }

                return;
            }
            default:
                luaL_errorL(state, "the state holds nil, booleans, numbers, text, vectors and tables, not a %s", luaL_typename(state, index));
        }
    }

    bool push_value(lua_State *state, Reader &reader, int depth)
    {
        uint8_t tag = 0;

        if (depth > ansekai::wire::kMaxDepth || !reader.byte(tag))
        {
            return false;
        }

        if (!lua_checkstack(state, 3))
        {
            return false;
        }

        switch (static_cast<Tag>(tag))
        {
            case Tag::Nil:
                lua_pushnil(state);
                return true;
            case Tag::False:
            case Tag::True:
                lua_pushboolean(state, tag == static_cast<uint8_t>(Tag::True));
                return true;
            case Tag::Int:
            {
                uint64_t raw = 0;

                if (!reader.varint(raw))
                {
                    return false;
                }

                lua_pushnumber(state, static_cast<double>(static_cast<int64_t>(raw >> 1) ^ -static_cast<int64_t>(raw & 1)));
                return true;
            }
            case Tag::Float:
            {
                double number = 0;

                if (!reader.f64(number))
                {
                    return false;
                }

                lua_pushnumber(state, number);
                return true;
            }
            case Tag::Text:
            {
                std::string text;

                if (!reader.text(text))
                {
                    return false;
                }

                lua_pushlstring(state, text.data(), text.size());
                return true;
            }
            case Tag::Vector:
            {
                float x = 0;
                float y = 0;
                float z = 0;

                if (!reader.f32(x) || !reader.f32(y) || !reader.f32(z))
                {
                    return false;
                }

                lua_pushvector(state, x, y, z);
                return true;
            }
            case Tag::List:
            {
                uint64_t count = 0;

                if (!reader.varint(count))
                {
                    return false;
                }

                lua_createtable(state, static_cast<int>(std::min<uint64_t>(count, 1024)), 0);

                for (uint64_t item = 1; item <= count; item++)
                {
                    if (!push_value(state, reader, depth + 1))
                    {
                        return false;
                    }

                    lua_rawseti(state, -2, static_cast<int>(item));
                }

                return true;
            }
            case Tag::Map:
            {
                uint64_t count = 0;

                if (!reader.varint(count))
                {
                    return false;
                }

                lua_createtable(state, 0, static_cast<int>(std::min<uint64_t>(count, 1024)));

                for (uint64_t item = 0; item < count; item++)
                {
                    std::string name;

                    if (!reader.text(name) || !push_value(state, reader, depth + 1))
                    {
                        return false;
                    }

                    lua_setfield(state, -2, name.c_str());
                }

                return true;
            }
        }

        return false;
    }

    int state_set(lua_State *state)
    {
        Replica &replica = replica_of(state);
        std::string key = read_key(state, 1);

        if (lua_isnoneornil(state, 2))
        {
            replica.remove(key);
            return 0;
        }

        Writer writer;

        write_value(state, 2, writer, 0);

        if (writer.bytes().size() > ansekai::plugins::replica::kMaxValueSize)
        {
            luaL_errorL(state, "a value of the state is %d KB at most", static_cast<int>(ansekai::plugins::replica::kMaxValueSize / 1024));
        }

        if (!replica.set(key, writer.take()))
        {
            luaL_errorL(state, "the state of a room holds %d keys and %d MB at most", static_cast<int>(ansekai::plugins::replica::kMaxKeys),
                        static_cast<int>(ansekai::plugins::replica::kMaxBytes / 1024 / 1024));
        }

        return 0;
    }

    int state_get(lua_State *state)
    {
        const std::string *value = replica_of(state).get(read_key(state, 1));

        if (value == nullptr)
        {
            lua_pushnil(state);
            return 1;
        }

        Reader reader(*value);

        if (!push_value(state, reader, 0))
        {
            luaL_errorL(state, "a value of the state is broken");
        }

        return 1;
    }

    int state_delete(lua_State *state)
    {
        lua_pushboolean(state, replica_of(state).remove(read_key(state, 1)) ? 1 : 0);

        return 1;
    }

    int state_keys(lua_State *state)
    {
        std::size_t length = 0;
        const char *prefix = luaL_optlstring(state, 1, "", &length);
        auto keys = replica_of(state).keys({prefix, length});

        lua_createtable(state, static_cast<int>(keys.size()), 0);

        for (std::size_t index = 0; index < keys.size(); index++)
        {
            lua_pushlstring(state, keys[index].data(), keys[index].size());
            lua_rawseti(state, -2, static_cast<int>(index + 1));
        }

        return 1;
    }
} // namespace

/**
 * Push the ansekai.room.state table
 */
void ansekai::plugins::replica::open(lua_State *state, RoomLink &room)
{
    const std::pair<const char *, lua_CFunction> functions[] = {{"set", state_set}, {"get", state_get}, {"delete", state_delete}, {"keys", state_keys}};

    lua_createtable(state, 0, static_cast<int>(std::size(functions)));

    for (const auto &[name, function] : functions)
    {
        lua_pushlightuserdata(state, &room);
        lua_pushcclosurek(state, function, name, 1, nullptr);
        lua_setfield(state, -2, name);
    }

    lua_setreadonly(state, -1, 1);
}
