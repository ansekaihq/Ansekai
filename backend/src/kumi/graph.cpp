#include "ansekai/kumi/graph.hpp"

#include "ansekai/core/json.hpp"

/**
 * Usings
 */
using json = nlohmann::json;

/**
 * Read the graph of a request
 */
ansekai::kumi::GraphField ansekai::kumi::read_graph(const json &body)
{
    GraphField field;
    auto found = body.find("graph");

    if (found == body.end())
    {
        return field;
    }

    field.present = true;

    if (found->is_null())
    {
        return field;
    }

    std::string text = found->dump();

    field.valid = found->is_object() && text.size() <= kMaxGraphSize;
    field.text = std::move(text);

    return field;
}

/**
 * The graph of a row
 */
json ansekai::kumi::graph_json(const db::Value &text)
{
    return text ? ansekai::core::parse_json(*text) : json(nullptr);
}
