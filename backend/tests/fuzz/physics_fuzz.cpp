#include "machine.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <string>

// Physics as the code of a game drives it: worlds, bodies and steps with any numbers a player could send through it,
// NaN, infinities, the largest floats, zero sizes, bodies used after they were removed
namespace
{
    class Bytes
    {
    public:
        Bytes(const uint8_t *data, std::size_t size) : data_(data), size_(size) {}

        bool empty() const
        {
            return at_ >= size_;
        }

        uint8_t next()
        {
            return at_ < size_ ? data_[at_++] : 0;
        }

    private:
        const uint8_t *data_;
        std::size_t size_;
        std::size_t at_ = 0;
    };

    std::string number(Bytes &bytes)
    {
        static const double kPicks[] = {0, -0.0, 1, -1, 0.5, 2, 10, 100, 1e-7, 1e-30, 1e-300, 1e7, 1e9, 1e15, 1e30, 3.4e38, 1e300, 9007199254740993.0, -1e30};
        uint8_t pick = bytes.next();

        switch (pick % 24)
        {
        case 19:
            return "(0/0)";
        case 20:
            return "math.huge";
        case 21:
            return "(-math.huge)";
        case 22:
        {
            // Any float the bytes make
            uint32_t raw = static_cast<uint32_t>(bytes.next()) | (static_cast<uint32_t>(bytes.next()) << 8) | (static_cast<uint32_t>(bytes.next()) << 16) |
                           (static_cast<uint32_t>(bytes.next()) << 24);
            float value;
            std::memcpy(&value, &raw, sizeof(value));
            return std::isnan(value) ? "(0/0)" : std::isinf(value) ? (value > 0 ? "math.huge" : "(-math.huge)") : std::format("{:.9g}", static_cast<double>(value));
        }
        case 23:
            return std::format("{}", static_cast<int>(bytes.next()) - 128);
        default:
            return std::format("{:.17g}", kPicks[pick % 19]);
        }
    }

    // A vector the way code writes it: vector.create, a list or a map, sometimes with a part missing or not a number
    std::string vec(Bytes &bytes)
    {
        switch (bytes.next() % 6)
        {
        case 0:
            return std::format("{{ {}, {} }}", number(bytes), number(bytes));
        case 1:
            return std::format("{{ x = {}, y = {}, z = {} }}", number(bytes), number(bytes), number(bytes));
        case 2:
            return std::format("{{ {}, \"a\", {} }}", number(bytes), number(bytes));
        case 3:
            return number(bytes);
        default:
            return std::format("vector.create({}, {}, {})", number(bytes), number(bytes), number(bytes));
        }
    }

    std::string motion(Bytes &bytes)
    {
        static const char *kMotions[] = {"\"static\"", "\"dynamic\"", "\"kinematic\"", "\"flying\"", "nil", "1"};
        return kMotions[bytes.next() % 6];
    }

    std::string flag(Bytes &bytes)
    {
        return bytes.next() % 2 == 0 ? "true" : "false";
    }

    // The options of a body, any of them may be left out
    std::string options(Bytes &bytes)
    {
        std::string text = "{";
        uint8_t mask = bytes.next();
        static const char *kNames[] = {"size", "position", "rotation", "velocity", "spin", "radius", "height", "length"};

        for (int index = 0; index < 8; index++)
        {
            if (mask & (1 << index))
            {
                text += std::format(" {} = {},", kNames[index], index < 5 ? vec(bytes) : number(bytes));
            }
        }

        uint8_t more = bytes.next();

        if (more & 1)
        {
            text += std::format(" motion = {},", motion(bytes));
        }

        if (more & 2)
        {
            text += std::format(" mass = {},", number(bytes));
        }

        if (more & 4)
        {
            text += std::format(" friction = {}, restitution = {},", number(bytes), number(bytes));
        }

        if (more & 8)
        {
            text += std::format(" sensor = {}, bullet = {}, fixedRotation = {},", flag(bytes), flag(bytes), flag(bytes));
        }

        return text + " }";
    }

    std::string world(Bytes &bytes)
    {
        return std::format("W[{}]", bytes.next() % 6 + 1);
    }

    std::string body(Bytes &bytes)
    {
        return std::format("B[{}]", bytes.next() % 16 + 1);
    }

    // One call, an error of it is the answer of the API and the next call goes on
    std::string call(Bytes &bytes)
    {
        switch (bytes.next() % 22)
        {
        case 0:
            return std::format("W[#W + 1] = ansekai.physics.world({{ maxBodies = {}, gravity = {} }})", number(bytes), vec(bytes));
        case 1:
            return std::format("W[#W + 1] = ansekai.physics2d.world({{ maxBodies = {}, gravity = {} }})", number(bytes), vec(bytes));
        case 2:
            return std::format("B[#B % 16 + 1] = {}:addBox({})", world(bytes), options(bytes));
        case 3:
            return std::format("B[#B % 16 + 1] = {}:addSphere({})", world(bytes), options(bytes));
        case 4:
            return std::format("B[#B % 16 + 1] = {}:addCapsule({})", world(bytes), options(bytes));
        case 5:
            return std::format("B[#B % 16 + 1] = {}:addCircle({})", world(bytes), options(bytes));
        case 6:
            return std::format("{}:step({})", world(bytes), number(bytes));
        case 7:
            return std::format("local hit = {}:raycast({}, {}) if hit then local _ = hit.point, hit.normal, hit.body end", world(bytes), vec(bytes), vec(bytes));
        case 8:
            return std::format("for _, c in {}:contacts() do local _ = c.a, c.b end", world(bytes));
        case 9:
            return std::format("local found = {}:body({}) if found then found:remove() end", world(bytes), number(bytes));
        case 10:
            return std::format("local _ = {}:bodyCount()", world(bytes));
        case 11:
            return std::format("{}:setPosition({})", body(bytes), vec(bytes));
        case 12:
            return std::format("{}:setRotation({})", body(bytes), vec(bytes));
        case 13:
            return std::format("{}:setAngle({})", body(bytes), number(bytes));
        case 14:
            return std::format("{}:setVelocity({})", body(bytes), vec(bytes));
        case 15:
            return std::format("{}:setSpin({})", body(bytes), bytes.next() % 2 == 0 ? vec(bytes) : number(bytes));
        case 16:
            return std::format("{}:addForce({})", body(bytes), vec(bytes));
        case 17:
            return std::format("{}:addImpulse({})", body(bytes), vec(bytes));
        case 18:
            return std::format("{}:moveTo({}, {})", body(bytes), vec(bytes), number(bytes));
        case 19:
            return std::format("{}:remove()", body(bytes));
        case 20:
        {
            std::string which = body(bytes);
            return std::format("local b = {} local _ = b:id(), b:valid(), b:position(), b:velocity(), b:spin(), b:active(), tostring(b), b == b", which);
        }
        default:
            return std::format("W[{}] = nil B[{}] = nil collectgarbage()", bytes.next() % 6 + 1, bytes.next() % 16 + 1);
        }
    }
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, std::size_t size)
{
    Bytes bytes(data, size);
    std::string source = "local W, B = {}, {}\nlocal function try(f) pcall(f) end\n";
    int calls = 0;

    // Some calls at the top, the rest in each tick, with the worlds stepping between
    std::string top;
    std::string each;

    while (!bytes.empty() && calls < 64)
    {
        std::string line = "try(function() " + call(bytes) + " end)\n";
        (calls % 3 == 0 ? each : top) += line;
        calls++;
    }

    source += top;
    // What the worlds give back is finite, a NaN in a position would go on to every player of the room
    std::string promise = R"(
for _, b in B do
    local ok, values = pcall(function() return b:valid() and { b:position(), b:velocity(), b:spin() } end)
    if ok and values then
        for _, value in values do
            local parts = type(value) == "number" and { value } or { value.x, value.y, value.z }
            for _, part in parts do
                if part ~= part or part == math.huge or part == -math.huge then ansekai.fail("fuzz-physics-not-finite") end
            end
        end
    end
end
)";

    source += "ansekai.tick(function(ctx, seconds)\n" + each + "for _, w in W do try(function() w:step(seconds) end) end\n" + promise + "end)\n";

    if (std::getenv("FUZZ_PRINT") != nullptr)
    {
        std::fputs(source.c_str(), stderr);
    }

    fuzz::run_loop(source, 4, 1.0 / 60);

    return 0;
}
