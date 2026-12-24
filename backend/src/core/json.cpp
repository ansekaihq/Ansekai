#include "ansekai/core/json.hpp"

/**
 * Usings
 */
using json = nlohmann::json;

/**
 * Does the text go deeper than this
 */
bool ansekai::core::too_deep(std::string_view text, int depth)
{
    int open = 0;
    bool quoted = false;

    for (std::size_t index = 0; index < text.size(); index++)
    {
        char letter = text[index];

        if (quoted)
        {
            if (letter == '\\')
            {
                index++; // The letter after it never ends the text
            }
            else if (letter == '"')
            {
                quoted = false;
            }
        }
        else if (letter == '"')
        {
            quoted = true;
        }
        else if (letter == '[' || letter == '{')
        {
            if (++open > depth)
            {
                return true;
            }
        }
        else if (letter == ']' || letter == '}')
        {
            open--;
        }
    }

    return false;
}

/**
 * Read a JSON text that came from outside
 */
json ansekai::core::parse_json(std::string_view text)
{
    return too_deep(text) ? json(json::value_t::discarded) : json::parse(text, nullptr, false);
}

/**
 * Bytes a value takes as text
 */
std::size_t ansekai::core::text_size(const json &value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace).size();
}

/**
 * Read a value that was saved before
 */
json ansekai::core::stored_json(std::string_view text)
{
    json value = parse_json(text);

    return value.is_discarded() ? json(nullptr) : value;
}
