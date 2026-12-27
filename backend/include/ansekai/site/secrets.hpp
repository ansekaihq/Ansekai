#pragma once

#include "ansekai/db/database.hpp"

#include <string>
#include <string_view>

// The secrets of site_settings (the network secret, the gossip key, the ticket and member keys, the tokens of the alerts), the secrets the main keeps for
// its nodes and the authenticator secrets of admins are locked in the database with a key that lives
// in a file on this server, so a copy of the database alone tells nothing. A value from before the lock is still read as it is and locked at the next start
namespace ansekai::site::secrets
{
    // Read the key file, make it when it isn't there and the folder lets it, a server without a key keeps its secrets as plain text and says so
    void configure(const std::string &key_path);

    // Lock a value for the database, empty values and values that are locked already stay as they are
    std::string seal(std::string_view value);

    // Open a value from the database, a plain value from before the lock comes back as it is
    std::string open(std::string_view value);

    // A key of its own for one purpose, made from the key of this server: what one of them signs or hides says nothing to another. Empty without a key file
    std::string derived(std::string_view purpose);

    // Lock the secrets of the alerts, the text is the JSON of the alerts
    std::string seal_alerts(const std::string &alerts);

    // Open the secrets of the alerts
    std::string open_alerts(const std::string &alerts);

    // Lock every secret that is still plain in the database. It throws when one is locked with a key this server doesn't have
    void seal_stored(db::Database &database);
} // namespace ansekai::site::secrets
