#include "ansekai/plugins/history.hpp"
#include "ansekai/plugins/replica.hpp"
#include "ansekai/wire/wire.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

using ansekai::plugins::history::History;
using ansekai::plugins::history::Kind;
using ansekai::plugins::history::Shape;
using ansekai::plugins::replica::Replica;
using ansekai::plugins::replica::Viewer;
using ansekai::wire::Reader;
using ansekai::wire::Writer;
using json = nlohmann::json;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    std::string value_of(const json &value)
    {
        Writer writer;

        writer.json(value);

        return writer.take();
    }

    // What a client of the binary format holds after a packet: numbers to keys and keys to values
    struct Client
    {
        std::map<uint64_t, std::string> names;
        std::map<std::string, json> state;
        uint64_t seq = 0;

        void apply(const std::string &packet)
        {
            Reader reader(packet);
            uint8_t kind = 0;
            uint8_t full = 0;
            uint64_t count = 0;
            double time = 0;

            ANSEKAI_CHECK(reader.byte(kind) && kind == ansekai::plugins::replica::kState);
            ANSEKAI_CHECK(reader.varint(seq) && reader.byte(full) && reader.f64(time));

            if (full == 1)
            {
                names.clear();
                state.clear();
            }

            ANSEKAI_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;
                std::string name;

                ANSEKAI_CHECK(reader.varint(id) && reader.text(name));
                names[id] = name;
            }

            ANSEKAI_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;
                json value;

                ANSEKAI_CHECK(reader.varint(id) && names.contains(id) && reader.json(value));
                state[names[id]] = value;
            }

            ANSEKAI_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;

                ANSEKAI_CHECK(reader.varint(id) && names.contains(id));
                state.erase(names[id]);
                names.erase(id);
            }

            ANSEKAI_CHECK(reader.done());
        }
    };

    void values_round_trip()
    {
        json value = {{"name", "Ömer"}, {"hp", 100}, {"speed", 2.5}, {"items", {1, -2, 300000}}, {"alive", true}, {"none", nullptr}};
        std::string bytes = value_of(value);

        ANSEKAI_CHECK(ansekai::wire::to_json(bytes) == value);
        ANSEKAI_CHECK(bytes.size() < value.dump().size());

        Writer writer;

        writer.vector(1.5f, -2.0f, 3.25f);
        ANSEKAI_CHECK(writer.bytes().size() == 13);
        ANSEKAI_CHECK((ansekai::wire::to_json(writer.bytes()) == json{{"x", 1.5}, {"y", -2.0}, {"z", 3.25}}));

        // Infinity and NaN of a client come as null in a vector too, like a number alone
        Writer broken;

        Writer alone;

        broken.vector(INFINITY, NAN, 1.0f);
        alone.byte(static_cast<uint8_t>(ansekai::wire::Tag::Float));
        alone.f64(-INFINITY);
        ANSEKAI_CHECK((ansekai::wire::to_json(broken.bytes()) == json{{"x", nullptr}, {"y", nullptr}, {"z", 1.0}}));
        ANSEKAI_CHECK(ansekai::wire::to_json(alone.bytes()).is_null());

        // Text of a client has to be UTF-8 to become JSON, as text or as a key
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x05\x02\xc3\xa9", 4)) == "\u00e9");
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x05\x01\xc5", 3)).is_null());
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x05\x02\xc0\xaf", 4)).is_null());
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x05\x03\xed\xa0\x80", 5)).is_null());
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x07\x01\x01\x98\x00", 5)).is_null());

        // Broken bytes are no value, a count can't ask for more than there is
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x06\xff\xff\xff\xff\x0f", 6)).is_null());
        ANSEKAI_CHECK(ansekai::wire::to_json(std::string("\x05\x09hi", 4)).is_null());
    }

    void reliable_players_get_only_changes()
    {
        Replica replica;
        Viewer viewer;
        Client client;

        ANSEKAI_CHECK(replica.set("players/a/position", value_of({1, 2, 3})));
        ANSEKAI_CHECK(replica.set("players/a/hp", value_of(100)));
        replica.flush();

        std::string first = replica.delta(viewer, 1.0, true);

        client.apply(first);
        ANSEKAI_CHECK(client.state.size() == 2 && client.state["players/a/hp"] == 100);
        ANSEKAI_CHECK(replica.delta(viewer, 1.0, true).empty());

        // Only hp changed, its key goes as a number now
        replica.set("players/a/hp", value_of(90));
        replica.set("players/a/position", value_of({1, 2, 3}));
        replica.flush();

        std::string second = replica.delta(viewer, 2.0, true);

        ANSEKAI_CHECK(second.find("players/a/hp") == std::string::npos && second.size() < 20);
        client.apply(second);
        ANSEKAI_CHECK(client.state["players/a/hp"] == 90 && client.state.size() == 2);

        replica.remove("players/a/position");
        replica.set("players/b/hp", value_of(50));
        replica.flush();
        client.apply(replica.delta(viewer, 3.0, true));
        ANSEKAI_CHECK(client.state.size() == 2 && !client.state.contains("players/a/position") && client.state["players/b/hp"] == 50);
        ANSEKAI_CHECK(replica.keys("players/b/") == std::vector<std::string>{"players/b/hp"});

        // JSON players get the same with names
        Viewer reader;
        json text = json::parse(replica.delta(reader, 3.0, false));

        ANSEKAI_CHECK(text["event"] == "room.state" && text["full"] == true && text["set"]["players/a/hp"] == 90 && text["set"].size() == 2);
    }

    void unreliable_players_resend_until_acked()
    {
        Replica replica;
        Viewer viewer;

        viewer.reliable = false;
        Client client;

        replica.set("score", value_of(1));
        replica.flush();

        std::string lost = replica.delta(viewer, 1.0, true);

        replica.set("score", value_of(2));
        replica.set("time", value_of(10));
        replica.flush();

        // The first packet never came, the second one still names the keys and is whole
        client.apply(replica.delta(viewer, 2.0, true));
        ANSEKAI_CHECK(client.state["score"] == 2 && client.state["time"] == 10);

        replica.ack(viewer, client.seq);
        ANSEKAI_CHECK(viewer.base == client.seq);

        replica.set("time", value_of(11));
        replica.flush();

        std::string next = replica.delta(viewer, 3.0, true);

        client.apply(next);
        ANSEKAI_CHECK(client.state["time"] == 11 && next.find("time") == std::string::npos);
        ANSEKAI_CHECK(!lost.empty());
    }

    // Keys that come and go all the time: what is remembered of them has a size, and a player that missed too much takes the whole state
    void removals_have_a_size()
    {
        Replica replica;
        Viewer late;
        Viewer steady;
        Client client;
        std::string tail(150, 'k');

        replica.set("stays", value_of(1));
        replica.flush();
        client.apply(replica.delta(late, 1.0, true));
        (void)replica.delta(steady, 1.0, true);

        // Inside one change nobody hears of them
        for (int index = 0; index < 100000; index++)
        {
            replica.set("short" + std::to_string(index), value_of(index));
            replica.remove("short" + std::to_string(index));
        }

        replica.flush();
        ANSEKAI_CHECK(replica.memory() < 1000);

        // Over many changes the oldest are forgotten
        for (int change = 0; change < 60; change++)
        {
            for (int index = 0; index < 2000; index++)
            {
                std::string key = std::to_string(index) + tail;

                change % 2 == 0 ? (void)replica.set(key, value_of(change)) : (void)replica.remove(key);
            }

            replica.flush();
            ANSEKAI_CHECK(replica.memory() < 4 * 1024 * 1024);

            // Whoever keeps up gets what changed and no more
            json text = json::parse(replica.delta(steady, 2.0, false));

            ANSEKAI_CHECK(text["full"] == false && text[change % 2 == 0 ? "set" : "removed"].size() == 2000);
        }

        json whole = json::parse(replica.delta(late, 3.0, false));

        ANSEKAI_CHECK(whole["full"] == true && whole["set"].size() == 1 && whole["set"]["stays"] == 1);
    }

    // A key that came in a packet nobody acked yet and went right after it leaves the screen of the player too
    void a_removal_reaches_a_player_before_its_ack()
    {
        Replica replica;
        Viewer viewer;
        json state = json::object();

        viewer.reliable = false;
        replica.set("base", value_of(1));
        replica.flush();
        (void)replica.delta(viewer, 1.0, false);
        replica.ack(viewer, replica.current());

        replica.set("ghost", value_of(2));
        replica.flush();
        ANSEKAI_CHECK(json::parse(replica.delta(viewer, 2.0, false))["set"].contains("ghost"));

        replica.remove("ghost");
        replica.flush();

        // In both formats, and it is told until the player acks a change after it
        std::string packet = replica.delta(viewer, 3.0, true);

        ANSEKAI_CHECK(json::parse(replica.delta(viewer, 3.0, false))["removed"] == json::array({"ghost"}));
        ANSEKAI_CHECK(packet.back() == 2 && packet[packet.size() - 2] == 1); // One removal, the key with the number 2
        replica.ack(viewer, replica.current());
        ANSEKAI_CHECK(replica.delta(viewer, 4.0, true).empty());
    }

    Shape sphere(const std::string &, float x, float y, float z, float radius, uint8_t part)
    {
        return {.kind = Kind::Sphere, .part = part, .radius = radius, .a = {x, y, z}, .b = {}};
    }

    void history_looks_back()
    {
        History history(4);
        uint8_t body = *history.part_index("body");

        // A target that moves one unit a frame along x
        for (int frame = 0; frame < 10; frame++)
        {
            history.begin(frame * 0.25);
            history.record("target", {sphere("body", static_cast<float>(frame), 0, 10, 0.5f, body)});
        }

        ANSEKAI_CHECK(history.newest() == 2.25 && history.oldest() == 1.25);

        // Between two frames it was in between
        auto hit = history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 100, {});

        ANSEKAI_CHECK(hit && hit->id == "target" && hit->part == "body" && std::abs(hit->distance - 9.5f) < 1e-3f);
        ANSEKAI_CHECK(!history.raycast(2.25, {7.0f, 0, 0}, {0, 0, 1}, 100, {}));
        ANSEKAI_CHECK(!history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 100, {"target"}));
        ANSEKAI_CHECK(!history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 5, {}));

        // Older than the second is the oldest frame
        ANSEKAI_CHECK(history.raycast(0.0, {5.0f, 0, 0}, {0, 0, 1}, 100, {}));
        ANSEKAI_CHECK(history.overlap(2.25, {9.0f, 0, 10.4f}, 0.2f, {}).size() == 1);

        // A body that is forgotten is gone from the next frames, the old ones still have it
        history.begin(2.5);
        history.forget("target");
        ANSEKAI_CHECK(history.at(2.5).empty() && history.at(2.25).size() == 1);

        // A capsule and a box
        History shapes(1);
        uint8_t part = *shapes.part_index("part");

        shapes.begin(1);
        shapes.record("pole", {{.kind = Kind::Capsule, .part = part, .radius = 0.5f, .a = {0, 0, 10}, .b = {0, 4, 10}}});
        shapes.record("crate", {{.kind = Kind::Box, .part = part, .radius = 0, .a = {5, 0, 10}, .b = {1, 1, 1}}});

        auto pole = shapes.raycast(1, {0, 2, 0}, {0, 0, 1}, 100, {});
        auto crate = shapes.raycast(1, {5, 0.5f, 0}, {0, 0, 1}, 100, {});
        auto end = shapes.raycast(1, {0, 4.3f, 0}, {0, 0, 1}, 100, {});

        ANSEKAI_CHECK(pole && pole->id == "pole" && std::abs(pole->distance - 9.5f) < 1e-3f && std::abs(pole->normal[2] + 1) < 1e-3f);
        ANSEKAI_CHECK(crate && crate->id == "crate" && std::abs(crate->distance - 9.0f) < 1e-3f);
        ANSEKAI_CHECK(end && end->id == "pole" && end->distance > 9.5f);

        // A 2D game: circles and rects on the plane, z of the ray and of the shapes means nothing there
        History flat(1);
        uint8_t plane = *flat.part_index("body");

        flat.begin(1);
        flat.record("blob", {{.kind = Kind::Sphere, .part = plane, .flat = true, .radius = 1, .a = {10, 0, 0}}});
        flat.record("wall", {{.kind = Kind::Box, .part = plane, .flat = true, .radius = 0, .a = {0, 10, 0}, .b = {2, 0.5f, 1e6f}}});
        flat.record("ball", {{.kind = Kind::Sphere, .part = plane, .radius = 1, .a = {-10, 0, 3}}}); // A sphere that drifted off the plane

        auto blob = flat.raycast2d(1, {0, 0, 7}, {1, 0, 0.4f}, 100, {});
        auto wall = flat.raycast2d(1, {1, 0, 0}, {0, 1, -2}, 100, {});
        auto ball = flat.raycast2d(1, {0, 0, 0}, {-1, 0, 0}, 100, {});

        ANSEKAI_CHECK(blob && blob->id == "blob" && std::abs(blob->distance - 9) < 1e-3f && blob->point[2] == 0 && std::abs(blob->normal[0] + 1) < 1e-3f);
        ANSEKAI_CHECK(wall && wall->id == "wall" && std::abs(wall->distance - 9.5f) < 1e-3f && std::abs(wall->normal[1] + 1) < 1e-3f && wall->normal[2] == 0);
        ANSEKAI_CHECK(ball && ball->id == "ball" && std::abs(ball->distance - 9) < 1e-3f);
        ANSEKAI_CHECK(!flat.raycast(1, {0, 0, 0}, {-1, 0, 0}, 100, {})); // The same ray in 3D passes under the sphere that drifted
        ANSEKAI_CHECK(!flat.raycast2d(1, {0, 0, 0}, {0, 0, 1}, 100, {}));
        ANSEKAI_CHECK(flat.overlap2d(1, {10, 1.5f, 50}, 0.6f, {}).size() == 1 && flat.overlap(1, {10, 1.5f, 50}, 0.6f, {}).empty());
        ANSEKAI_CHECK(flat.at(1).front().shapes.front().flat);
    }
} // namespace

int main()
{
    values_round_trip();
    reliable_players_get_only_changes();
    unreliable_players_resend_until_acked();
    removals_have_a_size();
    a_removal_reaches_a_player_before_its_ack();
    history_looks_back();

    std::puts("rooms tests passed");

    return 0;
}
