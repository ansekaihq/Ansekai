#include "anteiku/plugins/history.hpp"
#include "anteiku/plugins/replica.hpp"
#include "anteiku/wire/wire.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

using anteiku::plugins::history::History;
using anteiku::plugins::history::Kind;
using anteiku::plugins::history::Shape;
using anteiku::plugins::replica::Replica;
using anteiku::plugins::replica::Viewer;
using anteiku::wire::Reader;
using anteiku::wire::Writer;
using json = nlohmann::json;

// Stop the test if the condition is false, it also works in release builds
#define ANTEIKU_CHECK(condition)                                                                \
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

            ANTEIKU_CHECK(reader.byte(kind) && kind == anteiku::plugins::replica::kState);
            ANTEIKU_CHECK(reader.varint(seq) && reader.byte(full) && reader.f64(time));

            if (full == 1)
            {
                names.clear();
                state.clear();
            }

            ANTEIKU_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;
                std::string name;

                ANTEIKU_CHECK(reader.varint(id) && reader.text(name));
                names[id] = name;
            }

            ANTEIKU_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;
                json value;

                ANTEIKU_CHECK(reader.varint(id) && names.contains(id) && reader.json(value));
                state[names[id]] = value;
            }

            ANTEIKU_CHECK(reader.varint(count));

            for (uint64_t index = 0; index < count; index++)
            {
                uint64_t id = 0;

                ANTEIKU_CHECK(reader.varint(id) && names.contains(id));
                state.erase(names[id]);
                names.erase(id);
            }

            ANTEIKU_CHECK(reader.done());
        }
    };

    void values_round_trip()
    {
        json value = {{"name", "Ömer"}, {"hp", 100}, {"speed", 2.5}, {"items", {1, -2, 300000}}, {"alive", true}, {"none", nullptr}};
        std::string bytes = value_of(value);

        ANTEIKU_CHECK(anteiku::wire::to_json(bytes) == value);
        ANTEIKU_CHECK(bytes.size() < value.dump().size());

        Writer writer;

        writer.vector(1.5f, -2.0f, 3.25f);
        ANTEIKU_CHECK(writer.bytes().size() == 13);
        ANTEIKU_CHECK((anteiku::wire::to_json(writer.bytes()) == json{{"x", 1.5}, {"y", -2.0}, {"z", 3.25}}));

        // Broken bytes are no value, a count can't ask for more than there is
        ANTEIKU_CHECK(anteiku::wire::to_json(std::string("\x06\xff\xff\xff\xff\x0f", 6)).is_null());
        ANTEIKU_CHECK(anteiku::wire::to_json(std::string("\x05\x09hi", 4)).is_null());
    }

    void reliable_players_get_only_changes()
    {
        Replica replica;
        Viewer viewer;
        Client client;

        ANTEIKU_CHECK(replica.set("players/a/position", value_of({1, 2, 3})));
        ANTEIKU_CHECK(replica.set("players/a/hp", value_of(100)));
        replica.flush();

        std::string first = replica.delta(viewer, 1.0, true);

        client.apply(first);
        ANTEIKU_CHECK(client.state.size() == 2 && client.state["players/a/hp"] == 100);
        ANTEIKU_CHECK(replica.delta(viewer, 1.0, true).empty());

        // Only hp changed, its key goes as a number now
        replica.set("players/a/hp", value_of(90));
        replica.set("players/a/position", value_of({1, 2, 3}));
        replica.flush();

        std::string second = replica.delta(viewer, 2.0, true);

        ANTEIKU_CHECK(second.find("players/a/hp") == std::string::npos && second.size() < 20);
        client.apply(second);
        ANTEIKU_CHECK(client.state["players/a/hp"] == 90 && client.state.size() == 2);

        replica.remove("players/a/position");
        replica.set("players/b/hp", value_of(50));
        replica.flush();
        client.apply(replica.delta(viewer, 3.0, true));
        ANTEIKU_CHECK(client.state.size() == 2 && !client.state.contains("players/a/position") && client.state["players/b/hp"] == 50);
        ANTEIKU_CHECK(replica.keys("players/b/") == std::vector<std::string>{"players/b/hp"});

        // JSON players get the same with names
        Viewer reader;
        json text = json::parse(replica.delta(reader, 3.0, false));

        ANTEIKU_CHECK(text["event"] == "room.state" && text["full"] == true && text["set"]["players/a/hp"] == 90 && text["set"].size() == 2);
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
        ANTEIKU_CHECK(client.state["score"] == 2 && client.state["time"] == 10);

        replica.ack(viewer, client.seq);
        ANTEIKU_CHECK(viewer.base == client.seq && viewer.known.size() == 2);

        replica.set("time", value_of(11));
        replica.flush();

        std::string next = replica.delta(viewer, 3.0, true);

        client.apply(next);
        ANTEIKU_CHECK(client.state["time"] == 11 && next.find("time") == std::string::npos);
        ANTEIKU_CHECK(!lost.empty());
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

        ANTEIKU_CHECK(history.newest() == 2.25 && history.oldest() == 1.25);

        // Between two frames it was in between
        auto hit = history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 100, {});

        ANTEIKU_CHECK(hit && hit->id == "target" && hit->part == "body" && std::abs(hit->distance - 9.5f) < 1e-3f);
        ANTEIKU_CHECK(!history.raycast(2.25, {7.0f, 0, 0}, {0, 0, 1}, 100, {}));
        ANTEIKU_CHECK(!history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 100, {"target"}));
        ANTEIKU_CHECK(!history.raycast(2.125, {8.5f, 0, 0}, {0, 0, 1}, 5, {}));

        // Older than the second is the oldest frame
        ANTEIKU_CHECK(history.raycast(0.0, {5.0f, 0, 0}, {0, 0, 1}, 100, {}));
        ANTEIKU_CHECK(history.overlap(2.25, {9.0f, 0, 10.4f}, 0.2f, {}).size() == 1);

        // A body that is forgotten is gone from the next frames, the old ones still have it
        history.begin(2.5);
        history.forget("target");
        ANTEIKU_CHECK(history.at(2.5).empty() && history.at(2.25).size() == 1);

        // A capsule and a box
        History shapes(1);
        uint8_t part = *shapes.part_index("part");

        shapes.begin(1);
        shapes.record("pole", {{.kind = Kind::Capsule, .part = part, .radius = 0.5f, .a = {0, 0, 10}, .b = {0, 4, 10}}});
        shapes.record("crate", {{.kind = Kind::Box, .part = part, .radius = 0, .a = {5, 0, 10}, .b = {1, 1, 1}}});

        auto pole = shapes.raycast(1, {0, 2, 0}, {0, 0, 1}, 100, {});
        auto crate = shapes.raycast(1, {5, 0.5f, 0}, {0, 0, 1}, 100, {});
        auto end = shapes.raycast(1, {0, 4.3f, 0}, {0, 0, 1}, 100, {});

        ANTEIKU_CHECK(pole && pole->id == "pole" && std::abs(pole->distance - 9.5f) < 1e-3f && std::abs(pole->normal[2] + 1) < 1e-3f);
        ANTEIKU_CHECK(crate && crate->id == "crate" && std::abs(crate->distance - 9.0f) < 1e-3f);
        ANTEIKU_CHECK(end && end->id == "pole" && end->distance > 9.5f);
    }
} // namespace

int main()
{
    values_round_trip();
    reliable_players_get_only_changes();
    unreliable_players_resend_until_acked();
    history_looks_back();

    std::puts("rooms tests passed");

    return 0;
}
