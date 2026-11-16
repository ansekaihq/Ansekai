#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json.hpp>

#include <string>

// Kumi draws server code as nodes, the panel turns the graph into Luau and the server only ever runs that Luau
// The server keeps the graph next to the code so the panel can open it again, it never reads what is inside
namespace ansekai::kumi
{
    inline constexpr std::size_t kMaxGraphSize = 512 * 1024;

    // The graph a save or a create sent: left out keeps the one there, null turns the code back into plain Luau
    struct GraphField
    {
        bool present = false;
        bool valid = true;
        db::Value text; // JSON text, empty for null
    };

    GraphField read_graph(const nlohmann::json &body);

    // The graph of a row for the panel, null for plain Luau
    nlohmann::json graph_json(const db::Value &text);
} // namespace ansekai::kumi
