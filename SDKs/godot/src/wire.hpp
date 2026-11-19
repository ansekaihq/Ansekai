#pragma once

#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

// Values of Godot to the JSON of the SDK and back: a Vector3 goes as {"$v": [x, y, z]} and comes back a Vector3
namespace ansekai_godot
{
    godot::String to_json(const godot::Variant &value);

    // JSON numbers come as floats, like everywhere in Godot, a whole one as an int
    godot::Variant from_json(const char *text);
} // namespace ansekai_godot
