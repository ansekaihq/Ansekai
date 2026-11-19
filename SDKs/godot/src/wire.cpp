#include "wire.hpp"

#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <cmath>

/**
 * Usings
 */
using godot::Array;
using godot::Dictionary;
using godot::String;
using godot::Variant;

namespace
{
    Array numbers(double x, double y, double z)
    {
        Array list;

        list.push_back(x);
        list.push_back(y);
        list.push_back(z);
        return list;
    }

    Variant out(const Variant &value)
    {
        switch (value.get_type())
        {
        case Variant::VECTOR3:
        {
            godot::Vector3 vector = value;
            Dictionary wrapped;

            wrapped["$v"] = numbers(vector.x, vector.y, vector.z);
            return wrapped;
        }
        case Variant::VECTOR3I:
        {
            godot::Vector3i vector = value;
            Dictionary wrapped;

            wrapped["$v"] = numbers(vector.x, vector.y, vector.z);
            return wrapped;
        }
        case Variant::VECTOR2:
        {
            godot::Vector2 vector = value;
            Dictionary wrapped;

            wrapped["$v"] = numbers(vector.x, vector.y, 0);
            return wrapped;
        }
        case Variant::DICTIONARY:
        {
            Dictionary given = value;
            Dictionary copy;
            Array keys = given.keys();

            for (int64_t index = 0; index < keys.size(); index++)
            {
                copy[String(keys[index])] = out(given[keys[index]]);
            }

            return copy;
        }
        case Variant::ARRAY:
        {
            Array given = value;
            Array copy;

            for (int64_t index = 0; index < given.size(); index++)
            {
                copy.push_back(out(given[index]));
            }

            return copy;
        }
        default:
            return value;
        }
    }

    Variant in(const Variant &value)
    {
        if (value.get_type() == Variant::FLOAT)
        {
            double number = value;

            // A whole number reads as an int, a count of kills stays 3 and not 3.0
            return std::floor(number) == number && std::fabs(number) < 9007199254740992.0 ? Variant(static_cast<int64_t>(number)) : value;
        }

        if (value.get_type() == Variant::ARRAY)
        {
            Array given = value;
            Array copy;

            for (int64_t index = 0; index < given.size(); index++)
            {
                copy.push_back(in(given[index]));
            }

            return copy;
        }

        if (value.get_type() != Variant::DICTIONARY)
        {
            return value;
        }

        Dictionary given = value;

        if (given.size() == 1 && given.has("$v"))
        {
            Array parts = given["$v"];

            if (parts.size() == 3)
            {
                return godot::Vector3(static_cast<double>(parts[0]), static_cast<double>(parts[1]), static_cast<double>(parts[2]));
            }
        }

        Dictionary copy;
        Array keys = given.keys();

        for (int64_t index = 0; index < keys.size(); index++)
        {
            copy[keys[index]] = in(given[keys[index]]);
        }

        return copy;
    }
} // namespace

String ansekai_godot::to_json(const Variant &value)
{
    return godot::JSON::stringify(out(value));
}

Variant ansekai_godot::from_json(const char *text)
{
    if (text == nullptr || text[0] == '\0')
    {
        return Variant();
    }

    return in(godot::JSON::parse_string(String::utf8(text)));
}
