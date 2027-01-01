#include "ansekai/storage/objects.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/disk.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/server.hpp"
#include "ansekai/storage/storage.hpp"

#include "kura/kura.hpp"
#include "tsunagi/tsunagi.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using ansekai::core::Config;
using ansekai::core::thread_loop;
using ansekai::core::wait_for;
using ansekai::http::error_response;
using ansekai::http::Exchange;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::StreamContext;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kBearer = "Bearer ";
constexpr std::size_t kTokenSize = 64;      // Hex letters
constexpr std::size_t kPage = 1000;         // Files in one answer of the list
constexpr std::string_view kWorlds = "worlds/"; // In front of the game in the key of a world
constexpr std::size_t kPiece = 256 * 1024;  // Bytes in memory for a file on its way
constexpr std::size_t kMostLine = 8 * 1024; // Letters of what is said in front of the bytes of a file

namespace
{
    // Every bucket whose bytes nothing else could bring back
    constexpr std::array kBuckets = {ansekai::storage::kBucket, ansekai::storage::kSiteBucket};

    bool known_bucket(std::string_view name)
    {
        return std::ranges::contains(kBuckets, name);
    }

    // Is it the run of ansekai-backup: on this machine, without TLS, and with the token that stands in the file of root right now
    bool of_root(const Request &request, const std::string &path)
    {
        if (request.secure || !(request.peer.starts_with("127.") || request.peer == "::1" || request.peer.starts_with("::ffff:127.")))
        {
            return false;
        }

        std::ifstream file(path, std::ios::binary);
        std::string token(kTokenSize + 1, '\0');

        file.read(token.data(), static_cast<std::streamsize>(token.size()));
        token.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, file.gcount())));

        std::string_view given = request.header("Authorization");

        // Half a token, like of a file that is just written, is none
        return token.size() == kTokenSize && given.starts_with(kBearer) && ansekai::auth::same_text(given.substr(kBearer.size()), token);
    }

    json object_json(const kura::ObjectInfo &info)
    {
        return {{"bucket", info.bucket}, {"key", info.key}, {"size", info.size}, {"type", info.content_type}, {"sha256", info.etag}};
    }

    // The game in the key of a file
    std::string game_of(const json &object)
    {
        std::string key = object["key"].get<std::string>();

        key = key.starts_with(kWorlds) ? key.substr(kWorlds.size()) : key;

        return key.substr(0, key.find('/'));
    }

    // Whose each file is: one account alone doesn't get to fill the room there is for the copies of all
    void name_accounts(json &objects)
    {
        std::set<std::string> games;

        for (const json &object : objects)
        {
            games.insert(game_of(object));
        }

        std::map<std::string, std::string> owners;

        for (const auto &row : ansekai::db::thread_connection().query("SELECT id::text, owner_id FROM games WHERE id::text IN (SELECT jsonb_array_elements_text($1::jsonb))",
                                                                      {json(games).dump(-1, ' ', false, json::error_handler_t::replace)}))
        {
            owners[*row[0]] = *row[1];
        }

        for (json &object : objects)
        {
            auto owner = owners.find(game_of(object));

            object["account"] = owner == owners.end() ? "" : owner->second;
        }
    }

    // One page of a bucket in the order of the keys, the next one begins after the last key of this one. Without a server around it, like for the last copy of one
    // that moves, nobody asks whose they are: that copy has all of them
    Response list(const Request &request, const std::string &token, bool alone)
    {
        std::string bucket = request.query_value("bucket");

        if (!of_root(request, token) || !known_bucket(bucket))
        {
            return error_response(404, "not_found");
        }

        auto page = ansekai::storage::store().list(bucket, "", request.query_value("after"), kPage);
        json objects = json::array();

        // A server without a landing of its own never made that bucket
        if (!page && page.error() != kura::Error::BucketNotFound)
        {
            return error_response(500, "storage_failed");
        }

        if (page)
        {
            std::ranges::transform(page->objects, std::back_inserter(objects), object_json);
        }

        if (!alone && bucket == ansekai::storage::kBucket)
        {
            name_accounts(objects);
        }

        return {.body = json{{"objects", objects}, {"next", page && page->next ? *page->next : ""}}.dump(-1, ' ', false, json::error_handler_t::replace)};
    }

    // Gives the bytes of one file as they are
    class Download : public Exchange, public std::enable_shared_from_this<Download>
    {
    public:
        Download(StreamContext context, std::string bucket, std::string key) : context_(context), bucket_(std::move(bucket)), key_(std::move(key))
        {
        }

        void finish(std::function<void(Response)> answer) override
        {
            auto reader = ansekai::storage::store().get(context_.loop, bucket_, key_);

            if (!reader)
            {
                bool missing = reader.error() == kura::Error::NotFound || reader.error() == kura::Error::BucketNotFound;

                answer(error_response(missing ? 404 : 500, missing ? "file_not_found" : "storage_failed"));
                return;
            }

            reader_.emplace(std::move(*reader));
            answer({.content_type = "application/octet-stream", .length = reader_->remaining()});
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            buffer_.resize(kPiece);
            reader_->read(std::span<char>(buffer_.data(), buffer_.size()), [self = shared_from_this(), piece = std::move(piece)](std::expected<std::size_t, kura::Error> count)
                          { piece(count ? std::string_view(self->buffer_.data(), *count) : std::string_view()); });
        }

    private:
        StreamContext context_;
        std::string bucket_;
        std::string key_;
        std::optional<kura::ObjectReader> reader_;
        std::string buffer_;
    };

    std::string folder_of(const Config &config)
    {
        return config.storage_path.empty() ? ANSEKAI_SOURCE_DIR "/storage" : config.storage_path;
    }

    // What a line in front of the bytes of a file says about it
    struct Said
    {
        std::string bucket;
        std::string key;
        std::string type;
        uint64_t size = 0;
        std::string sha256;
    };

    Said said_in(const std::string &line)
    {
        json value = ansekai::core::parse_json(line);
        auto text = [&value](const char *name) { return value.is_object() && value.contains(name) && value[name].is_string() ? value[name].get<std::string>() : ""; };
        Said said{text("bucket"), text("key"), text("type"), 0, text("sha256")};

        if (!known_bucket(said.bucket) || said.key.empty() || said.type.empty() || said.sha256.size() != 64 || !value.contains("size") || !value["size"].is_number_unsigned())
        {
            throw std::runtime_error("a line isn't what is said of a file");
        }

        said.size = value["size"].get<uint64_t>();

        return said;
    }

    // Hand over the bytes of a file on stdin piece by piece
    void take_bytes(uint64_t size, const std::function<void(std::string_view)> &take)
    {
        std::string buffer(kPiece, '\0');

        while (size > 0)
        {
            std::cin.read(buffer.data(), static_cast<std::streamsize>(std::min<uint64_t>(size, buffer.size())));

            if (std::cin.gcount() <= 0)
            {
                throw std::runtime_error("the files end in the middle of one");
            }

            size -= static_cast<uint64_t>(std::cin.gcount());
            take(std::string_view(buffer.data(), static_cast<std::size_t>(std::cin.gcount())));
        }
    }

    // Write one file. It shows only once all of its bytes are the ones its line named, false when they aren't or when the store takes no such name: a copy of a
    // server somebody was in may hold one, and the others still come back
    bool put_one(tsunagi::Loop &loop, const Said &said)
    {
        auto &store = ansekai::storage::store();
        auto failed = [&said](kura::Error error) { return std::runtime_error(std::format("a file of {} bytes can't be stored: {}", said.size, kura::describe(error))); };

        if (!std::ranges::contains(store.buckets(), said.bucket))
        {
            if (auto made = wait_for<void>(loop, [&](kura::DoneCallback done) { store.create_bucket(loop, said.bucket, std::move(done)); }); !made)
            {
                throw failed(made.error());
            }
        }

        auto writer = store.put(loop, said.bucket, said.key, {.content_type = said.type, .metadata = {}});

        if (!writer && writer.error() != kura::Error::InvalidName && writer.error() != kura::Error::TooLarge)
        {
            throw failed(writer.error());
        }

        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr);

        take_bytes(said.size, [&](std::string_view piece)
        {
            EVP_DigestUpdate(hash.get(), piece.data(), piece.size());

            if (!writer)
            {
                return;
            }

            if (auto written = wait_for<void>(loop, [&](kura::DoneCallback done) { writer->write(piece, std::move(done)); }); !written)
            {
                throw failed(written.error());
            }
        });

        std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
        unsigned int length = 0;
        std::string hex;

        EVP_DigestFinal_ex(hash.get(), digest.data(), &length);

        for (unsigned int index = 0; index < length; index++)
        {
            hex += std::format("{:02x}", digest[index]);
        }

        if (!writer || hex != said.sha256)
        {
            return false;
        }

        if (auto info = wait_for<kura::ObjectInfo>(loop, [&](kura::Callback<kura::ObjectInfo> done) { writer->finish(std::move(done)); }); !info)
        {
            throw failed(info.error());
        }

        return true;
    }
} // namespace

/**
 * Add the routes that give the files to ansekai-backup
 */
void ansekai::storage::objects::add_routes(http::Router &router, const Config &config, bool alone)
{
    std::string token = config.copy_token_path;

    router.add("GET", "/objects", [token, alone](const Request &request) { return list(request, token, alone); }, http::RouteMode::Blocking);
    router.add_stream("GET", "/objects/bytes", [token](const Request &request, uint64_t, StreamContext context) -> std::expected<std::shared_ptr<Exchange>, Response>
    {
        std::string bucket = request.query_value("bucket");

        if (!of_root(request, token) || !known_bucket(bucket))
        {
            return std::unexpected(error_response(404, "not_found"));
        }

        return std::make_shared<Download>(context, bucket, request.query_value("key"));
    });
}

/**
 * Only these routes, for a server that was stopped for good
 */
int ansekai::storage::objects::serve(const Config &config)
{
    storage::open(folder_of(config));

    // On this machine whatever the settings say: Caddy still leads /api to this port and finds nothing here
    http::Server server({.address = "127.0.0.1", .port = config.port, .workers = 1, .blocking_threads = 2});

    add_routes(server.router(), config, true);
    std::cout << "only the files are given, to ansekai-backup on port " << config.port << std::endl;
    server.run();

    return EXIT_FAILURE;
}

/**
 * Take the files of a copy
 */
int ansekai::storage::objects::put(const Config &config)
{
    storage::open(folder_of(config));

    tsunagi::Loop &loop = thread_loop();
    uint64_t written = 0;
    uint64_t there = 0;
    uint64_t wrong = 0;
    std::string line;

    std::ios::sync_with_stdio(false);

    while (std::getline(std::cin, line))
    {
        if (line.size() > kMostLine)
        {
            throw std::runtime_error("a line is longer than what is said of a file");
        }

        Said said = said_in(line);
        auto known = store().head(said.bucket, said.key);

        if (known && known->size == said.size && known->etag == said.sha256)
        {
            take_bytes(said.size, [](std::string_view) {});
            there++;
            continue;
        }

        (put_one(loop, said) ? written : wrong)++;
    }

    std::cout << json{{"ok", true}, {"written", written}, {"there", there}, {"wrong", wrong}}.dump() << std::endl;

    return EXIT_SUCCESS;
}
