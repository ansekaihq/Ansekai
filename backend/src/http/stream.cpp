#include "ansekai/http/stream.hpp"

/**
 * Usings
 */
using ansekai::http::Exchange;

/**
 * Take a piece of the body, a route that takes no body throws it away
 */
void Exchange::write(std::string, std::function<void(bool)> done)
{
    done(true);
}

/**
 * Give the next piece of the answer, a route that has no long answer never gets here
 */
void Exchange::read(std::function<void(std::string_view)> piece)
{
    piece({});
}
