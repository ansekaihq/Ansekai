#include "ansekai/site/hero.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/disk.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/http/range.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/storage/storage.hpp"

#include "kura/kura.hpp"
#include "tsunagi/tsunagi.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <expected>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <utility>
#include <vector>

using ansekai::core::is_uuid;
using ansekai::core::wait_for;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::StreamContext;
using nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kSiteBucket = "site"; // Apart from the files of games, no plan and no sweep of theirs counts these
constexpr std::size_t kMaxVideo = 16 * 1024 * 1024;
constexpr std::size_t kMaxPicture = 2 * 1024 * 1024;
constexpr std::size_t kMaxScenes = 20;
constexpr std::ptrdiff_t kMaxAlt = 300; // Letters
constexpr int kMaxFiles = 100; // With the ones that no scene has yet
constexpr std::size_t kPiece = 256 * 1024;
constexpr std::array<std::string_view, 4> kFileFields = {"wide", "wideStill", "tall", "tallStill"};

namespace
{
    struct Stored
    {
        std::string type;
        uint64_t size = 0;
        std::string etag;
    };

    // The scenes and the files they name, a visitor never waits for the database
    struct State
    {
        json scenes = json::object();
        json shown = json::object();
        std::map<std::string, Stored> files;
    };

    std::mutex mutex;
    std::shared_ptr<const State> current = std::make_shared<State>();

    std::shared_ptr<const State> state()
    {
        std::scoped_lock lock(mutex);

        return current;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The files that the scenes name
    std::set<std::string> files_of(const json &scenes)
    {
        std::set<std::string> found;

        for (const json &scene : scenes.value("scenes", json::array()))
        {
            for (std::string_view field : kFileFields)
            {
                if (std::string id = text_field(scene, field.data()); !id.empty())
                {
                    found.insert(id);
                }
            }
        }

        return found;
    }

    // A name of a scene that comes with the server
    bool is_built_in(std::string_view id)
    {
        return !id.empty() && id.size() <= 20 && std::ranges::all_of(id, [](char letter) { return letter >= 'a' && letter <= 'z'; });
    }

    bool is_color(std::string_view text)
    {
        return text.size() == 7 && text.front() == '#' && std::ranges::all_of(text.substr(1), [](char letter) { return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f'); });
    }

    // Take the bytes of files out of the store, then their rows: what fails in between is tried again by the next one
    void forget(Database &database, const std::vector<std::string> &ids)
    {
        if (ids.empty())
        {
            return;
        }

        tsunagi::Loop loop({.entries = 64});

        for (const std::string &id : ids)
        {
            auto removed = wait_for<void>(loop, [&](kura::DoneCallback done) { ansekai::storage::store().remove(loop, kSiteBucket, id, std::move(done)); });

            if (!removed && removed.error() != kura::Error::NotFound && removed.error() != kura::Error::BucketNotFound)
            {
                std::cerr << "a file of the landing can't be deleted: " << kura::describe(removed.error()) << std::endl;
                continue;
            }

            database.query("DELETE FROM hero_files WHERE id = $1", {id});
        }
    }

    Response admin_list(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return {.body = json{{"hero", state()->scenes}, {"limits", {{"video", kMaxVideo}, {"picture", kMaxPicture}, {"scenes", kMaxScenes}}}}.dump()};
    }

    Response admin_save(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);
        std::string wrong = "invalid_request";
        auto scenes = ansekai::auth::is_json(request) ? ansekai::site::hero::read(body, wrong) : std::nullopt;

        if (!scenes)
        {
            return error_response(400, wrong);
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<std::string> gone;

        {
            ansekai::db::Transaction transaction(database);
            ansekai::db::line_up(database, "hero scenes");

            std::map<std::string, std::string> kinds;

            for (const auto &row : database.query("SELECT id, kind FROM hero_files"))
            {
                kinds[*row[0]] = *row[1];
            }

            // Every file has to be there, and to be what the scene shows it as
            for (const json &scene : (*scenes)["scenes"])
            {
                for (std::string_view field : kFileFields)
                {
                    std::string id = text_field(scene, field.data());
                    auto kind = kinds.find(id);

                    if (!id.empty() && (kind == kinds.end() || kind->second != (field.ends_with("Still") ? "picture" : "video")))
                    {
                        return error_response(400, "file_not_found");
                    }
                }
            }

            auto before = files_of(ansekai::core::parse_json(*database.query("SELECT hero::text FROM site_settings").front()[0]));
            auto now = files_of(*scenes);

            // What a scene had and no scene has any more, and what was brought long ago for one that was never saved
            for (const auto &row : database.query("SELECT id, created_at < now() - interval '1 day' FROM hero_files"))
            {
                if (!now.contains(*row[0]) && (before.contains(*row[0]) || *row[1] == "t"))
                {
                    gone.push_back(*row[0]);
                }
            }

            database.query("UPDATE site_settings SET hero = $1::jsonb", {scenes->dump()});
            transaction.commit();
        }

        ansekai::site::hero::load(database);

        // Nobody finds them any more. They are only room on the disk, the scenes are saved whatever becomes of them
        try
        {
            forget(database, gone);
        }
        catch (const std::exception &error)
        {
            std::cerr << "old files of the landing stay for now: " << error.what() << std::endl;
        }

        return {.body = json{{"hero", state()->scenes}}.dump()};
    }

    // Takes a video or a picture of the admin. It is small enough for the memory, so it is looked at as a whole before anything of it is kept
    class Upload : public ansekai::http::Exchange, public std::enable_shared_from_this<Upload>
    {
    public:
        Upload(StreamContext context, bool video, uint64_t size) : context_(context), video_(video), size_(size)
        {
        }

        void write(std::string bytes, std::function<void(bool)> done) override
        {
            if (bytes_.size() + bytes.size() > size_)
            {
                failure_ = error_response(413, "file_too_large");
                done(false);
                return;
            }

            bytes_ += bytes;
            done(true);
        }

        void finish(std::function<void(Response)> answer) override
        {
            if (failure_)
            {
                answer(*failure_);
                return;
            }

            bool accepted = context_.blocking.submit(ansekai::core::Lane{"hero", "hero"}, [returning = ansekai::http::Returning(context_.jobs), self = shared_from_this(), answer]
            {
                Response response = error_response(500, "storage_failed");

                try
                {
                    response = self->keep();
                }
                catch (const std::exception &error)
                {
                    std::cerr << "a file of the landing can't be kept: " << error.what() << std::endl;
                }

                self->context_.loop.post([answer, response] { answer(response); });
            });

            if (!accepted)
            {
                answer(ansekai::http::busy_response());
            }
        }

    private:
        // Runs on the thread pool
        Response keep()
        {
            auto type = video_ ? ansekai::site::hero::video_type(bytes_) : ansekai::site::hero::picture_type(bytes_);

            if (!type)
            {
                return error_response(400, video_ ? "invalid_video" : "invalid_picture");
            }

            auto &database = ansekai::db::thread_connection();
            std::string id = *database.query("SELECT gen_random_uuid()").front()[0];
            tsunagi::Loop loop({.entries = 64});
            auto &store = ansekai::storage::store();

            if (!std::ranges::contains(store.buckets(), std::string(kSiteBucket)))
            {
                auto made = wait_for<void>(loop, [&](kura::DoneCallback done) { store.create_bucket(loop, kSiteBucket, std::move(done)); });

                if (!made && made.error() != kura::Error::BucketExists)
                {
                    return error_response(made.error() == kura::Error::NoSpace ? 507 : 500, made.error() == kura::Error::NoSpace ? "disk_full" : "storage_failed");
                }
            }

            // The row first: bytes without one would lie there for good, a row without bytes goes with the next save
            database.query("INSERT INTO hero_files (id, kind, content_type, size, etag) VALUES ($1, $2, $3, $4::bigint, '')", {id, video_ ? "video" : "picture", *type, std::to_string(bytes_.size())});

            auto writer = store.put(loop, kSiteBucket, id, {.content_type = *type, .metadata = {}});
            auto written = writer ? wait_for<void>(loop, [&](kura::DoneCallback done) { writer->write(bytes_, std::move(done)); }) : std::expected<void, kura::Error>(std::unexpected(writer.error()));
            auto info = written ? wait_for<kura::ObjectInfo>(loop, [&](kura::Callback<kura::ObjectInfo> done) { writer->finish(std::move(done)); })
                                : std::expected<kura::ObjectInfo, kura::Error>(std::unexpected(written.error()));

            if (!info)
            {
                forget(database, {id});

                return error_response(info.error() == kura::Error::NoSpace ? 507 : 500, info.error() == kura::Error::NoSpace ? "disk_full" : "storage_failed");
            }

            database.query("UPDATE hero_files SET etag = $2 WHERE id = $1", {id, info->etag});

            return {.status = 201, .body = json{{"id", id}, {"type", *type}, {"size", bytes_.size()}}.dump()};
        }

        StreamContext context_;
        bool video_;
        uint64_t size_;
        std::string bytes_;
        std::optional<Response> failure_;
    };

    std::expected<std::shared_ptr<ansekai::http::Exchange>, Response> open_upload(const Request &request, uint64_t size, StreamContext context)
    {
        if (!ansekai::site::admin_of(request))
        {
            return std::unexpected(error_response(404, "not_found"));
        }

        std::string kind = request.query_value("kind");

        if ((kind != "video" && kind != "picture") || size == 0)
        {
            return std::unexpected(error_response(400, "invalid_request"));
        }

        if (size > (kind == "video" ? kMaxVideo : kMaxPicture))
        {
            return std::unexpected(error_response(413, "file_too_large"));
        }

        if (std::stoi(*ansekai::db::thread_connection().query("SELECT count(*) FROM hero_files").front()[0]) >= kMaxFiles)
        {
            return std::unexpected(error_response(403, "too_many_files"));
        }

        if (!ansekai::storage::has_room(size))
        {
            return std::unexpected(error_response(507, "disk_full"));
        }

        return std::make_shared<Upload>(context, kind == "video", size);
    }

    // Gives a file of a scene, a part of it when the browser asks for one: Safari plays no video without
    class Download : public ansekai::http::Exchange, public std::enable_shared_from_this<Download>
    {
    public:
        Download(StreamContext context, std::string id, Stored file, std::optional<ansekai::http::Range> range) : context_(context), id_(std::move(id)), file_(std::move(file)), range_(range)
        {
        }

        void finish(std::function<void(Response)> answer) override
        {
            auto range = range_ ? std::optional(kura::Range{range_->offset, range_->length}) : std::nullopt;
            auto reader = ansekai::storage::store().get(context_.loop, kSiteBucket, id_, range);

            if (!reader)
            {
                bool missing = reader.error() == kura::Error::NotFound || reader.error() == kura::Error::BucketNotFound;

                answer(error_response(missing ? 404 : 500, missing ? "file_not_found" : "storage_failed"));
                return;
            }

            Response response{.status = range_ ? 206 : 200, .content_type = file_.type, .length = reader->remaining()};

            response.headers.emplace_back("ETag", "\"" + file_.etag + "\"");
            response.headers.emplace_back("Accept-Ranges", "bytes");
            // Another file gets another id. A site that isn't public yet stays out of the caches between
            response.headers.emplace_back("Cache-Control", std::format("{}, max-age=31536000, immutable", ansekai::site::settings()->is_public ? "public" : "private"));
            response.headers.emplace_back("X-Content-Type-Options", "nosniff");
            response.headers.emplace_back("Content-Security-Policy", "default-src 'none'; sandbox");
            response.headers.emplace_back("Cross-Origin-Resource-Policy", "same-origin");

            if (range_)
            {
                response.headers.emplace_back("Content-Range", std::format("bytes {}-{}/{}", range_->offset, range_->offset + range_->length - 1, file_.size));
            }

            reader_.emplace(std::move(*reader));
            answer(std::move(response));
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            buffer_.resize(kPiece);
            reader_->read(std::span<char>(buffer_.data(), buffer_.size()), [self = shared_from_this(), piece = std::move(piece)](std::expected<std::size_t, kura::Error> count)
                          { piece(count ? std::string_view(self->buffer_.data(), *count) : std::string_view()); });
        }

    private:
        StreamContext context_;
        std::string id_;
        Stored file_;
        std::optional<ansekai::http::Range> range_;
        std::optional<kura::ObjectReader> reader_;
        std::string buffer_;
    };

    std::expected<std::shared_ptr<ansekai::http::Exchange>, Response> open_download(const Request &request, uint64_t, StreamContext context)
    {
        auto known = state();
        auto file = known->files.find(request.query_value("id"));

        if (file == known->files.end())
        {
            return std::unexpected(error_response(404, "file_not_found"));
        }

        if (request.header("If-None-Match") == "\"" + file->second.etag + "\"")
        {
            return std::unexpected(Response{.status = 304, .headers = {{"ETag", "\"" + file->second.etag + "\""}}});
        }

        bool invalid = false;
        auto range = ansekai::http::parse_range(request.header("Range"), file->second.size, invalid);

        if (invalid)
        {
            Response refused = error_response(416, "invalid_range");

            refused.headers.emplace_back("Content-Range", std::format("bytes */{}", file->second.size));
            return std::unexpected(std::move(refused));
        }

        return std::make_shared<Download>(context, file->first, file->second, range);
    }
} // namespace

/**
 * The kind of a video by its first bytes
 */
std::optional<std::string> ansekai::site::hero::video_type(std::string_view bytes)
{
    // An MP4 starts with a box named ftyp that says what it is, the brands of QuickTime and of pictures aren't for a page
    if (bytes.size() >= 16 && bytes.substr(4, 4) == "ftyp")
    {
        constexpr std::array<std::string_view, 12> kBrands = {"isom", "iso2", "iso3", "iso4", "iso5", "iso6", "mp41", "mp42", "avc1", "av01", "M4V ", "MSNV"};

        return std::ranges::contains(kBrands, bytes.substr(8, 4)) ? std::optional<std::string>("video/mp4") : std::nullopt;
    }

    // WebM is Matroska with its own name in the head
    if (bytes.starts_with("\x1a\x45\xdf\xa3") && bytes.substr(0, 64).contains("webm"))
    {
        return "video/webm";
    }

    return std::nullopt;
}

/**
 * The kind of a picture by its first bytes
 */
std::optional<std::string> ansekai::site::hero::picture_type(std::string_view bytes)
{
    if (bytes.starts_with("\x89PNG\r\n\x1a\n"))
    {
        return "image/png";
    }

    if (bytes.starts_with("\xff\xd8\xff"))
    {
        return "image/jpeg";
    }

    return bytes.size() >= 12 && bytes.starts_with("RIFF") && bytes.substr(8, 4) == "WEBP" ? std::optional<std::string>("image/webp") : std::nullopt;
}

/**
 * Read what the admin saves
 */
std::optional<json> ansekai::site::hero::read(const json &body, std::string &wrong)
{
    wrong = "invalid_request";

    auto scenes = body.is_object() ? body.find("scenes") : body.end();
    std::string order = body.is_object() ? text_field(body, "order") : "";

    if ((order != "turn" && order != "random") || scenes == body.end() || !scenes->is_array())
    {
        return std::nullopt;
    }

    if (scenes->size() > kMaxScenes)
    {
        wrong = "too_many_scenes";
        return std::nullopt;
    }

    json clean = json::array();
    std::set<std::string> ids;
    bool any = false;

    for (const json &scene : *scenes)
    {
        std::string id = scene.is_object() ? text_field(scene, "id") : "";
        auto shown = scene.is_object() ? scene.find("shown") : scene.end();

        if ((!is_built_in(id) && !is_uuid(id)) || !ids.insert(id).second || shown == scene.end() || !shown->is_boolean())
        {
            return std::nullopt;
        }

        any = any || shown->get<bool>();

        json kept = {{"id", id}, {"shown", shown->get<bool>()}};

        // Everything else about one that comes with the server is in the frontend
        if (is_built_in(id))
        {
            clean.push_back(std::move(kept));
            continue;
        }

        std::string words = text_field(scene, "words");
        std::string sky = text_field(scene, "sky");
        auto focus = scene.find("focus");
        auto alt = scene.find("alt");

        if ((words != "light" && words != "dark") || !is_color(sky) || focus == scene.end() || !focus->is_number_integer() || focus->get<int64_t>() < 0 || focus->get<int64_t>() > 100 ||
            alt == scene.end() || !alt->is_object())
        {
            return std::nullopt;
        }

        for (const char *language : {"en", "tr"})
        {
            std::string text = text_field(*alt, language);

            // Letters and not bytes, the panel counts them the same way
            if (std::ranges::count_if(text, [](char letter) { return (static_cast<unsigned char>(letter) & 0xC0) != 0x80; }) > kMaxAlt)
            {
                wrong = "alt_too_long";
                return std::nullopt;
            }

            kept["alt"][language] = text;
        }

        // Who can't see the video hears what it shows
        if (kept["alt"]["en"].get<std::string>().empty() && kept["alt"]["tr"].get<std::string>().empty())
        {
            wrong = "alt_missing";
            return std::nullopt;
        }

        for (std::string_view field : kFileFields)
        {
            std::string file = text_field(scene, field.data());

            if (!file.empty() && !is_uuid(file))
            {
                return std::nullopt;
            }

            if (!file.empty())
            {
                kept[std::string(field)] = file;
            }
        }

        // The one for tall screens may be left out, but a video never comes without its first picture
        if (!kept.contains("wide") || !kept.contains("wideStill") || kept.contains("tall") != kept.contains("tallStill"))
        {
            return std::nullopt;
        }

        kept["words"] = words;
        kept["sky"] = sky;
        kept["focus"] = focus->get<int>();
        clean.push_back(std::move(kept));
    }

    if (!any)
    {
        wrong = "nothing_shown";
        return std::nullopt;
    }

    return json{{"order", order}, {"scenes", std::move(clean)}};
}

/**
 * Read the scenes from the database
 */
void ansekai::site::hero::load(Database &database)
{
    // One after the other: a look from before a change never replaces the one from after it
    static std::mutex loading;
    std::scoped_lock turn(loading);
    auto rows = database.query("SELECT hero::text FROM site_settings");

    if (rows.empty())
    {
        return;
    }

    auto loaded = std::make_shared<State>();

    loaded->scenes = ansekai::core::parse_json(*rows.front()[0]);

    if (!loaded->scenes.is_object())
    {
        loaded->scenes = json::object();
    }

    if (loaded->scenes.contains("scenes"))
    {
        loaded->shown = {{"order", loaded->scenes.value("order", "turn")}, {"scenes", json::array()}};

        for (const json &scene : loaded->scenes["scenes"])
        {
            if (scene.value("shown", false))
            {
                loaded->shown["scenes"].push_back(scene);
            }
        }
    }

    auto named = files_of(loaded->scenes);

    for (const auto &row : database.query("SELECT id, content_type, size, etag FROM hero_files WHERE etag <> ''"))
    {
        if (named.contains(*row[0]))
        {
            loaded->files[*row[0]] = {*row[1], std::stoull(*row[2]), *row[3]};
        }
    }

    std::scoped_lock lock(mutex);

    current = std::move(loaded);
}

/**
 * What a visitor gets
 */
json ansekai::site::hero::shown()
{
    return state()->shown;
}

/**
 * Add the routes
 */
void ansekai::site::hero::add_routes(ansekai::http::Router &router)
{
    router.add_stream("GET", "/api/site/hero", open_download);
    router.add("GET", "/api/admin/hero", [](const Request &request) { return admin_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/hero", [](const Request &request) { return admin_save(request); }, RouteMode::Blocking);
    router.add_stream("POST", "/api/admin/hero/upload", open_upload);
}
