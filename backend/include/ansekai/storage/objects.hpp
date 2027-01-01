#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/http/router.hpp"

namespace ansekai::storage::objects
{
    // Give ansekai-backup the files in the store, so that the locked copies of this server have them: GET /objects lists them and GET /objects/bytes gives one.
    // Only root reads all files of all games: it writes a token for each run and takes it away after it, and without that file the routes aren't there.
    // They stand outside of /api, Caddy never leads anybody here. The list says whose each file is, unless the routes are alone without a database
    void add_routes(http::Router &router, const core::Config &config, bool alone = false);

    // These two routes and nothing else, for a server that was stopped for good: its last copy is made while nothing can change any more. It opens no
    // database and runs until it is stopped
    int serve(const core::Config &config);

    // Take the files of a copy from stdin into the store of a server that doesn't run: a line of JSON says bucket, key, type, size and sha256, then its bytes
    // follow. What is there already stays, so a run that was cut begins again. A file whose bytes aren't the ones its line names is left out and counted
    int put(const core::Config &config);
} // namespace ansekai::storage::objects
