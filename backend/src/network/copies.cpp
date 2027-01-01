#include "ansekai/network/copies.hpp"

#include "ansekai/core/places.hpp"
#include "ansekai/http/file_stream.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/network.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using ansekai::http::Exchange;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::StreamContext;
using ansekai::http::error_response;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kKeyHeader = "X-Ansekai-Network-Key";
constexpr std::size_t kNumberDigits = 10;       // A copy is named by the second it was made in
constexpr std::size_t kPackLetters = 64;        // A pack by the hash of what is in it
constexpr std::size_t kMostListed = 8;          // ansekai-backup leaves three
constexpr std::size_t kMostText = 4096;         // Bytes of what is said about a copy
constexpr std::size_t kDownloadsOfAddress = 2;  // At once, one that reads slowly on purpose keeps no other member waiting
constexpr std::size_t kDownloads = 16;          // And of everyone together

// A server asks once an hour and takes one copy a night. The key of the network is on every member: one that was broken into can't make this server send
// the same file around the clock
constexpr ansekai::limits::Rule kListsOfAddress{ansekai::limits::Scope::SameIp, 3600, 240, 0};
constexpr ansekai::limits::Rule kFilesOfAddress{ansekai::limits::Scope::SameIp, 3600, 30, 0};

// Packs have 32 MB at most, a member that begins to keep copies takes all of them once. With the key of the network somebody could ask from many addresses, and
// what leaves a server costs money: above that nobody gets one, which the owner hears as a copy that isn't whole
constexpr ansekai::limits::Rule kPacksOfAddress{ansekai::limits::Scope::SameIp, 24 * 3600, 600, 0};
constexpr ansekai::limits::Rule kPacksOfAll{ansekai::limits::Scope::AnyIp, 24 * 3600, 2000, 0};

namespace
{
    // The number of a copy and nothing else: a name that is only digits can't leave the folder
    bool is_number(std::string_view text)
    {
        return text.size() == kNumberDigits && std::ranges::all_of(text, [](char letter) { return letter >= '0' && letter <= '9'; });
    }

    bool is_pack(std::string_view text)
    {
        return text.size() == kPackLetters && std::ranges::all_of(text, [](char letter) { return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f'); });
    }

    // The start of a small file, empty when it isn't there or longer than it may be
    std::optional<std::string> small_text(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        std::string text(kMostText + 1, '\0');
        file.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, file.gcount())));

        return text.empty() || text.size() > kMostText ? std::nullopt : std::optional(std::move(text));
    }

    std::string hex_of(std::string_view bytes)
    {
        static constexpr char kDigits[] = "0123456789abcdef";
        std::string text;
        text.reserve(bytes.size() * 2);

        for (unsigned char byte : bytes)
        {
            text += kDigits[byte >> 4];
            text += kDigits[byte & 15];
        }

        return text;
    }

    // Whether a caller gets an answer at all: a member, and not more often than one needs
    std::optional<Response> refused(const Request &request, std::string_view what, const std::vector<ansekai::limits::Rule> &rules)
    {
        static ansekai::limits::Limiter limiter;

        if (!ansekai::network::is_network_key(request.header(kKeyHeader)))
        {
            return error_response(403, "wrong_key");
        }

        auto verdict = limiter.check(what, {.rules = rules, .allow = {}, .block = {}}, request.peer);

        if (verdict.status == 0)
        {
            return std::nullopt;
        }

        return Response{.status = 429, .body = json{{"error", "too_many_requests"}, {"retryAfter", verdict.retry_after}}.dump()};
    }

    // What ansekai-backup says about each copy with its signature, the newest first, byte for byte: the signature is over the exact text
    Response list(const Request &request, const std::filesystem::path &folder)
    {
        if (auto no = refused(request, "copies", {kListsOfAddress}))
        {
            return *no;
        }

        std::vector<std::string> numbers;
        std::error_code error;

        for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error))
        {
            if (entry->path().extension() == ".json" && is_number(entry->path().stem().string()))
            {
                numbers.push_back(entry->path().stem().string());
            }
        }

        std::ranges::sort(numbers, std::greater());
        numbers.resize(std::min(numbers.size(), kMostListed));

        json copies = json::array();

        for (const auto &number : numbers)
        {
            auto text = small_text(folder / (number + ".json"));
            auto signature = small_text(folder / (number + ".json.sig"));

            if (text && signature && json::accept(*text))
            {
                copies.push_back({{"copy", *text}, {"signature", hex_of(*signature)}});
            }
        }

        return {.body = json{{"copies", copies}}.dump()};
    }

    // Stream one file to a member. Its place is taken until the answer is over or its connection went
    std::expected<std::shared_ptr<Exchange>, Response> give(const Request &request, StreamContext context, const std::filesystem::path &path)
    {
        static ansekai::core::Places places(kDownloadsOfAddress, kDownloads);

        auto place = places.take(request.peer);

        if (!place)
        {
            return std::unexpected(ansekai::http::busy_response());
        }

        auto stream = ansekai::http::stream_file(context, path, "application/octet-stream", std::make_shared<ansekai::core::Places::Place>(std::move(*place)));

        return stream ? std::expected<std::shared_ptr<Exchange>, Response>(stream) : std::unexpected(error_response(404, "no_copy"));
    }

    // A copy, or the list of the packs with the files of players that belong to it
    std::expected<std::shared_ptr<Exchange>, Response> file(const Request &request, StreamContext context, const std::filesystem::path &folder, std::string_view ending)
    {
        if (auto no = refused(request, "copies/file", {kFilesOfAddress}))
        {
            return std::unexpected(*no);
        }

        std::string number = request.query_value("number");

        if (!is_number(number))
        {
            return std::unexpected(error_response(400, "invalid_copy"));
        }

        return give(request, context, folder / (number + std::string(ending)));
    }

    // Some of the locked files of players. One pack stays the same for months and many copies name it, so a member takes each once
    std::expected<std::shared_ptr<Exchange>, Response> pack(const Request &request, StreamContext context, const std::filesystem::path &folder)
    {
        if (auto no = refused(request, "copies/pack", {kPacksOfAddress, kPacksOfAll}))
        {
            return std::unexpected(*no);
        }

        std::string name = request.query_value("name");

        if (!is_pack(name))
        {
            return std::unexpected(error_response(400, "invalid_copy"));
        }

        return give(request, context, folder / "packs" / name);
    }
} // namespace

/**
 * Add the routes of the locked copies
 */
void ansekai::network::copies::add_routes(http::Router &router, const core::Config &config)
{
    std::filesystem::path folder = config.copies_path;

    router.add("GET", "/api/network/copies", [folder](const Request &request) { return list(request, folder); }, http::RouteMode::Blocking);
    router.add_stream("GET", "/api/network/copies/file", [folder](const Request &request, uint64_t, StreamContext context) { return file(request, context, folder, ".age"); });
    router.add_stream("GET", "/api/network/copies/files", [folder](const Request &request, uint64_t, StreamContext context) { return file(request, context, folder, ".files"); });
    router.add_stream("GET", "/api/network/copies/pack", [folder](const Request &request, uint64_t, StreamContext context) { return pack(request, context, folder); });
}
