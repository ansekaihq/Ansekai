#include "ansekai/network/releases.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/stream.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/network/protocol.hpp"
#include "ansekai/network/rollouts.hpp"
#include "ansekai/site/site.hpp"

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

    // Whether the units, scripts and settings around this server came with the release it runs. install.sh writes down whose they are once it is done with
    // them: "whole" is this release or a newer one that went back since, "unfinished" an install that was cut off, which the next take finishes, and
    // "files" one of an older ansekai-release that knows nothing of it and put only the files there
    std::string_view around(const ansekai::core::Config &config)
    {
        int64_t running = ansekai::network::protocol::release_of(ansekai::network::protocol::software());
        std::ifstream file(std::filesystem::path(config.release_state_path) / "system");
        int64_t system = -1;

        if (running < 0 || (file >> system && system >= running))
        {
            return "whole";
        }

        return file.is_open() ? "unfinished" : "files";
    }

    // A manifest that is there with its signature. Of a link the file it points at: release.sh turns latest.json to the next release while
    // this reads, the text and the signature have to be of one release
    std::optional<std::filesystem::path> signed_manifest(const std::filesystem::path &path)
    {
        std::error_code error;
        auto real = std::filesystem::canonical(path, error);

        return !error && std::filesystem::exists(real.string() + ".sig", error) ? std::optional(real) : std::nullopt;
    }

    // Whether most servers of the network run the release of a manifest
    bool most_run(const std::filesystem::path &path)
    {
        auto text = file_text(path);
        json manifest = text ? ansekai::core::parse_json(*text) : json();

        if (!manifest.is_object() || !manifest.contains("sequence") || !manifest["sequence"].is_number_integer())
        {
            return false;
        }

        auto health = ansekai::network::gossip::health();
        int64_t sequence = manifest["sequence"].get<int64_t>();
        auto on_it = std::ranges::count_if(health, [sequence](const auto &member) { return ansekai::network::protocol::release_of(member.second.software) >= sequence; });

        return on_it * 2 >= static_cast<std::ptrdiff_t>(health.size());
    }

    // The manifest this server gives: the newest one the main signed and runs, or the one this member installed and that passed its health check
    // A node that starts wants the approved one, a release whose canary still runs it alone or that was stopped isn't for it.
    // A release.sh from before that says nothing of what it wants and takes only the files of a release when it starts, without the units and scripts
    // that come with them: it gets one only while the main asks its nodes, those installs are whole
    std::optional<std::filesystem::path> manifest_path(const Request &request, const ansekai::core::Config &config)
    {
        std::string want = request.query_value("want");
        std::filesystem::path releases = config.releases_path;

        if (auto latest = signed_manifest(releases / "latest.json"))
        {
            auto &database = ansekai::db::thread_connection();

            if (want.empty())
            {
                return ansekai::network::rollouts::asking(database) ? latest : std::nullopt;
            }

            if (want != "approved")
            {
                return latest;
            }

            auto sequence = ansekai::network::rollouts::approved(database);

            return sequence ? signed_manifest(releases / ("release-" + std::to_string(*sequence) + ".json")) : std::nullopt;
        }

        std::filesystem::path state = config.release_state_path;
        std::error_code error;
        auto installed = signed_manifest(state / "manifest.json");

        // Still under its health check, it may go back in a moment. Whether the main asks its nodes now only the main knows
        if (!installed || want.empty() || std::filesystem::exists(state / "trying", error))
        {
            return std::nullopt;
        }

        // While the main is away a node that starts takes what the network runs, not what its canary tries
        return want != "approved" || most_run(*installed) ? installed : std::nullopt;
    }

    // The bytes go as they are, a signature is over the exact text
    Response release(const Request &request, const ansekai::core::Config &config)
    {
        if (!ansekai::network::is_network_key(request.header(kKeyHeader)))
        {
            return error_response(403, "wrong_key");
        }

        auto path = manifest_path(request, config);
        auto manifest = path ? file_text(*path) : std::nullopt;
        auto signature = path ? file_text(path->string() + ".sig") : std::nullopt;
        auto list = signed_manifest(config.release_keys_path); // The same with the list of keys, its name leads to one list with its signature
        auto keys = list ? file_text(*list) : std::nullopt;
        auto keys_signature = list ? file_text(list->string() + ".sig") : std::nullopt;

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
            bool accepted = context_.blocking.submit([returning = ansekai::http::Returning(context_.jobs), self = shared_from_this(), piece]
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

    // Only the main asks a node to take a release, with a ticket of its own
    bool from_main(const Request &request)
    {
        auto ticket = ansekai::network::homes::read_ticket(request);

        return ansekai::site::settings()->role == "node" && ticket && ticket->user == "-" && ticket->game == "-";
    }

    // The rollout of the main asks for its release: the file starts ansekai-release take as root, which takes the newest release of the network
    // The server itself can't install anything, at most it makes a node take a release that is signed already
    Response take(const Request &request, const ansekai::core::Config &config)
    {
        if (!from_main(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!body.is_object() || !body.contains("sequence") || !body["sequence"].is_number_integer() || !body.contains("id") || !body["id"].is_number_integer())
        {
            return error_response(400, "invalid_request");
        }

        std::filesystem::path folder = config.update_path;
        std::filesystem::path part = folder / "take.json.part";
        std::error_code error;
        std::filesystem::create_directories(folder, error);

        {
            std::ofstream file(part, std::ios::trunc);
            file << json{{"sequence", body["sequence"]}, {"id", body["id"]}}.dump();

            if (!file)
            {
                return error_response(500, "not_written");
            }
        }

        std::filesystem::rename(part, folder / "take.json", error);

        return error ? error_response(500, "not_written") : Response{.body = "{}"};
    }

    // What ansekai-release take did last: its state, the release it took and the line it ended with, the release this server runs and whether its units
    // and scripts came with it
    Response take_state(const Request &request, const ansekai::core::Config &config)
    {
        if (!from_main(request))
        {
            return error_response(404, "not_found");
        }

        auto text = file_text(std::filesystem::path(config.update_path) / "take-state.json");
        json state = text ? ansekai::core::parse_json(*text) : json::object();
        std::error_code error;

        if (!state.is_object())
        {
            state = json::object();
        }

        state["system"] = around(config);
        state["runs"] = ansekai::network::protocol::release_of(ansekai::network::protocol::software());
        // Asked and not started yet, the unit of systemd starts it in a moment
        state["asked"] = std::filesystem::exists(std::filesystem::path(config.update_path) / "take.json", error);

        return {.body = state.dump()};
    }
} // namespace

/**
 * Add the routes of releases
 */
void ansekai::network::releases::add_routes(http::Router &router, const core::Config &config)
{
    router.add("GET", "/api/network/release", [&config](const Request &request) { return release(request, config); }, http::RouteMode::Blocking);
    router.add("POST", "/api/network/release/take", [&config](const Request &request) { return take(request, config); }, http::RouteMode::Blocking);
    router.add("GET", "/api/network/release/take", [&config](const Request &request) { return take_state(request, config); }, http::RouteMode::Blocking);
    router.add_stream("GET", "/api/network/release/package", [&config](const Request &request, uint64_t, StreamContext context) { return package(request, context, config); });
}
