#pragma once

#include "ansekai/http/router.hpp"

// The MCP server at /mcp: an AI assistant like Claude Code or Cursor works on the games of its user with an OAuth token
// Streamable HTTP without streams, every call is one JSON-RPC request and its answer
// A tool is a route of the panel called with the same token, so it can do no more than the scopes and games the user allowed
// /mcp/docs is a server of its own for everybody: it searches and reads the public docs without a token, and has nothing else
namespace ansekai::mcp
{
    // The routes of /mcp and /mcp/docs, the router is kept to call the routes of the panel from the tools
    void add_routes(http::Router &router);
} // namespace ansekai::mcp
