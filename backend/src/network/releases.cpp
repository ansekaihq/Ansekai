#include "ansekai/network/releases.hpp"

#include "ansekai/core/thread_pool.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/network/network.hpp"

#include "tsunagi/tsunagi.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <expected>
#include <functional>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <sstream>
#include <string>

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
constexpr std::size_t kPieceBytes = 256 * 1024;

namespace
{
    std::optional<std::string> file_text(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);

        if (!file)
        {
            return std::nullopt;
        }

        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    std::string hex_of(const std::string &bytes)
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

    // The manifest this server gives: the newest one the main signed, or the one this member installed
    std::optional<std::filesystem::path> manifest_path(const ansekai::core::Config &config)
    {
        for (auto path : {std::filesystem::path(config.releases_path) / "latest.json", std::filesystem::path(config.release_state_path) / "manifest.json"})
        {
            std::error_code error;

            if (std::filesystem::exists(path, error) && std::filesystem::exists(path.string() + ".sig", error))
            {
                return path;
            }
        }

        return std::nullopt;
    }

    // The bytes go as they are, a signature is over the exact text
    Response release(const Request &request, const ansekai::core::Config &config)
    {
        if (!ansekai::network::is_network_key(request.header(kKeyHeader)))
        {
            return error_response(403, "wrong_key");
        }

        auto path = manifest_path(config);
        auto manifest = path ? file_text(*path) : std::nullopt;
        auto signature = path ? file_text(path->string() + ".sig") : std::nullopt;
        auto keys = file_text(config.release_keys_path);
        auto keys_signature = file_text(config.release_keys_path + ".sig");

        if (!manifest || !signature || !keys || !keys_signature)
        {
            return error_response(404, "no_release");
        }

        return {.body = json{{"manifest", *manifest}, {"signature", hex_of(*signature)}, {"keys", *keys}, {"keysSignature", hex_of(*keys_signature)}}.dump()};
    }

    // A package read in pieces on the thread pool, the loop only sends them
    class Package : public Exchange, public std::enable_shared_from_this<Package>
    {
    public:
        Package(StreamContext context, std::filesystem::path path, uint64_t size) : context_(context), path_(std::move(path)), size_(size), file_(path_, std::ios::binary) {}

        void finish(std::function<void(Response)> answer) override
        {
            answer({.content_type = "application/gzip", .length = size_});
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            bool accepted = context_.blocking.submit([self = shared_from_this(), piece]
            {
                auto bytes = std::make_shared<std::string>(kPieceBytes, '\0');
                self->file_.read(bytes->data(), static_cast<std::streamsize>(bytes->size()));
                bytes->resize(static_cast<std::size_t>(std::max<std::streamsize>(0, self->file_.gcount())));

                // An empty piece closes the connection, a file that ended early is a broken answer
                self->context_.loop.post([bytes, piece] { piece(*bytes); });
            });

            if (!accepted)
            {
                piece({});
            }
        }

    private:
        StreamContext context_;
        std::filesystem::path path_;
        uint64_t size_;
        std::ifstream file_;
    };

    std::expected<std::shared_ptr<Exchange>, Response> package(const Request &request, StreamContext context, const ansekai::core::Config &config)
    {
        if (!ansekai::network::is_network_key(request.header(kKeyHeader)))
        {
            return std::unexpected(error_response(403, "wrong_key"));
        }

        // Only a package by its name in the folder of releases, a path can't reach anything else
        static const std::regex kName(R"(ansekai-[A-Za-z0-9._-]+\.tar\.gz)");
        std::string name = request.query_value("name");

        if (!std::regex_match(name, kName) || name.find("..") != std::string::npos)
        {
            return std::unexpected(error_response(400, "invalid_package"));
        }

        std::filesystem::path path = std::filesystem::path(config.releases_path) / name;
        std::error_code error;
        auto size = std::filesystem::file_size(path, error);

        if (error)
        {
            return std::unexpected(error_response(404, "no_package"));
        }

        return std::make_shared<Package>(context, path, size);
    }
} // namespace

/**
 * Add the routes of releases
 */
void ansekai::network::releases::add_routes(http::Router &router, const core::Config &config)
{
    router.add("GET", "/api/network/release", [&config](const Request &request) { return release(request, config); }, http::RouteMode::Blocking);
    router.add_stream("GET", "/api/network/release/package", [&config](const Request &request, uint64_t, StreamContext context) { return package(request, context, config); });
}
