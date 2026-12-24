#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string_view>

namespace ansekai::core
{
    // Lists and objects inside each other that a JSON text may have. A value goes 32 deep at most, the rest is for what is written around it
    inline constexpr int kMaxJsonDepth = 64;

    // Does the text go deeper than this
    bool too_deep(std::string_view text, int depth = kMaxJsonDepth);

    // Read a JSON text that came from outside. A broken one and one that is too deep are both discarded: writing and copying a value
    // calls itself once for each level, so a deep value never comes into being
    nlohmann::json parse_json(std::string_view text);

    // Bytes a value takes as text, also one with a text that is no UTF-8: code of games cuts letters in half, the calls between servers replace those
    std::size_t text_size(const nlohmann::json &value);

    // Read a value that was saved before, one that can't be read is null
    nlohmann::json stored_json(std::string_view text);
} // namespace ansekai::core
