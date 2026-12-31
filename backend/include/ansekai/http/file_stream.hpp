#pragma once

#include "ansekai/http/response.hpp"
#include "ansekai/http/stream.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>

namespace ansekai::http
{
    // Answer with a file of this machine, read in pieces on the thread pool so its size doesn't matter. The path is one the caller made itself, a name of a
    // request never gets here unchecked. Empty when there is no plain file. What is held stays until the answer is over, like a place of a limit
    std::shared_ptr<Exchange> stream_file(StreamContext context, const std::filesystem::path &path, std::string content_type, std::shared_ptr<void> held = nullptr);
} // namespace ansekai::http
