#pragma once

#include "ansekai/http/router.hpp"

// The MCP server at /mcp: an AI assistant like Claude Code or Cursor works on the games of its user with an OAuth token
// Streamable HTTP without streams, every call is one JSON-RPC request and its answer
// A tool is a route of the panel called with the same token, so it can do no more than the scopes and games the user allowed
namespace ansekai::mcp
{
    // The routes of /mcp, the router is kept to call the routes of the panel from the tools
    void add_routes(http::Router &router);
} // namespace ansekai::mcp
