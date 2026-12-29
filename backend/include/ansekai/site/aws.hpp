#pragma once

#include <chrono>
#include <string>
#include <vector>

// Calls to Amazon, signed with Signature Version 4
namespace ansekai::site::aws
{
    struct Key
    {
        std::string id;
        std::string secret;
    };

    // One call. The path has nothing in it that would need an escape
    struct Call
    {
        std::string service; // As the signature names it, like "ses"
        std::string region;
        std::string host;
        std::string path = "/";
        std::string type;    // Of the body
        std::string target;  // What the services with one path are asked for, empty for the others
        std::string body;
    };

    // The header lines that go along with the call, good for some minutes around this time
    std::vector<std::string> signed_headers(const Key &key, const Call &call, std::chrono::sys_seconds now, const std::string &method = "POST");
} // namespace ansekai::site::aws
