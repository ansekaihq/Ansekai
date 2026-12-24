#include "ansekai/storage/routes.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/storage/storage.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/usage.hpp"

#include "tsunagi/tsunagi.hpp"
#include "kura/kura.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <format>
#include <iostream>
#include <optional>
#include <string>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::http::error_response;
using ansekai::http::Exchange;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::http::StreamContext;
using ansekai::players::GameAccess;
using ansekai::players::Player;
using ansekai::players::SessionState;
using ansekai::storage::Commit;
using ansekai::storage::File;
using ansekai::storage::Folder;
using ansekai::storage::NewFile;
using ansekai::storage::Settings;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::size_t kReadPiece = 256 * 1024; // Bytes that go to the socket at once
constexpr int kDefaultPageSize = 50;
constexpr int kMaxPageSize = 100;
constexpr int64_t kMaxSettingFileSize = 5ll * 1000 * 1000 * 1000;

namespace
{
    // What a failed write of a file tells the client: too large, a disk out of space, or something else of the disk
    Response write_failure(kura::Error error)
    {
        if (error == kura::Error::TooLarge)
        {
            return error_response(413, "file_too_large");
        }

        if (error == kura::Error::NoSpace || ansekai::storage::disk_full())
        {
            return error_response(507, "disk_full");
        }

        return error_response(500, "storage_failed");
    }

    // An answer to a game client says where its module wants it and where the bytes of its files go
    Response named(Response response, const GameAccess &access)
    {
        response.headers.emplace_back("X-Ansekai-Files", ansekai::storage::file_road(access));
        return ansekai::players::name_protocol(std::move(response), access);
    }

    struct Range
    {
        uint64_t offset = 0;
        uint64_t length = 0;
    };

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<std::string> optional_text(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? std::optional(field->get<std::string>()) : std::nullopt;
    }

    int page_size(const json &body)
    {
        auto field = body.find("limit");

        return field != body.end() && field->is_number_integer() ? std::clamp(field->get<int>(), 1, kMaxPageSize) : kDefaultPageSize;
    }

    // A private file of someone else looks the same as a file that isn't there
    bool readable(const File &file, const std::optional<Player> &player)
    {
        return file.access == "public" || (player && (file.access == "players" || player->id == file.owner_id));
    }

    // An empty token means no player, a wrong one answers with its error
    std::optional<Response> session_of(const std::string &game_id, std::string_view token, std::optional<Player> &player)
    {
        if (token.empty())
        {
            return std::nullopt;
        }

        Player found;

        switch (ansekai::players::session_player(ansekai::db::thread_connection(), game_id, token, found))
        {
        case SessionState::Missing:
            return error_response(401, "not_signed_in");
        case SessionState::Expired:
            return error_response(401, "token_expired");
        case SessionState::Active:
            break;
        }

        player = std::move(found);

        return std::nullopt;
    }

    Response page_json(const ansekai::storage::FilePage &page, const std::function<bool(const File &)> &shown, const std::vector<ansekai::storage::Folder> &folders)
    {
        json files = json::array();
        json children = json::array();

        for (const File &file : page.files)
        {
            if (shown(file))
            {
                files.push_back(ansekai::storage::file_json(file));
            }
        }

        for (const auto &folder : folders)
        {
            children.push_back(ansekai::storage::folder_json(folder));
        }

        return {.body = json{{"files", files}, {"folders", children}, {"next", page.next.empty() ? json(nullptr) : json(page.next)}}.dump()};
    }

    // No folder in a list means every folder, an empty one means the root
    bool folder_param(const json &params, std::optional<std::string> &folder)
    {
        auto field = params.find("folder");

        if (field == params.end() || field->is_null())
        {
            return true;
        }

        folder = field->is_string() ? ansekai::storage::clean_folder(field->get<std::string>()) : std::nullopt;

        return folder.has_value();
    }

    Response url_json(const File &file, const json &params)
    {
        auto field = params.find("expiresIn");
        int64_t seconds = field != params.end() && field->is_number_integer() ? field->get<int64_t>() : ansekai::storage::kDefaultUrlSeconds;

        if (seconds < 1 || seconds > ansekai::storage::kMaxUrlSeconds)
        {
            return error_response(400, "invalid_expiry");
        }

        return {.body = json{{"url", ansekai::storage::sign_url(ansekai::db::thread_connection(), file, seconds)}}.dump()};
    }

    Response update_json(const std::string &game_id, const File &file, const json &params)
    {
        auto name = optional_text(params, "name");
        auto access = optional_text(params, "access");
        std::optional<std::string> folder;

        if (!folder_param(params, folder))
        {
            return error_response(400, "invalid_folder");
        }

        if (name && !ansekai::storage::valid_name(*name))
        {
            return error_response(400, "invalid_file_name");
        }

        if (access && !ansekai::storage::known_access(*access))
        {
            return error_response(400, "invalid_access");
        }

        File changed;

        if (!ansekai::storage::update_file(ansekai::db::thread_connection(), game_id, file.id, name, access, folder, changed))
        {
            return error_response(404, "file_not_found");
        }

        return {.body = json{{"file", ansekai::storage::file_json(changed)}}.dump()};
    }

    // Calls of clients and of server code share these, who may do what is decided before
    std::optional<File> file_of(const std::string &game_id, const json &params)
    {
        std::string id = text_field(params, "id");

        if (!is_uuid(id))
        {
            return std::nullopt;
        }

        auto file = ansekai::storage::find_file(ansekai::db::thread_connection(), id);

        return file && file->game_id == game_id ? file : std::nullopt;
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = ansekai::players::request_access(request, "storage");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = ansekai::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return named(std::move(stop), *access);
        }

        return named(ansekai::storage::client_call(*access, method, params, ansekai::players::request_token(request)), *access);
    }

    std::optional<Range> parse_range(std::string_view header, uint64_t size, bool &invalid)
    {
        invalid = false;

        // Only one range, a header this server doesn't understand gets the whole file
        if (!header.starts_with("bytes=") || header.find(',') != std::string_view::npos)
        {
            return std::nullopt;
        }

        std::string_view spec = header.substr(6);
        std::size_t dash = spec.find('-');

        if (dash == std::string_view::npos)
        {
            return std::nullopt;
        }

        auto number = [](std::string_view text, uint64_t &value)
        {
            auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);

            return !text.empty() && error == std::errc() && end == text.data() + text.size();
        };

        uint64_t first = 0;
        uint64_t last = 0;
        std::string_view left = spec.substr(0, dash);
        std::string_view right = spec.substr(dash + 1);

        if (left.empty())
        {
            // The last bytes
            if (!number(right, last) || last == 0)
            {
                return std::nullopt;
            }

            last = std::min(last, size);

            if (size == 0)
            {
                invalid = true;
                return std::nullopt;
            }

            return Range{size - last, last};
        }

        if (!number(left, first) || (!right.empty() && (!number(right, last) || last < first)))
        {
            return std::nullopt;
        }

        if (first >= size)
        {
            invalid = true;
            return std::nullopt;
        }

        last = right.empty() ? size - 1 : std::min(last, size - 1);

        return Range{first, last - first + 1};
    }

    // A value for the query of a request, every byte but the plain ones as %XX
    std::string url_encode(const std::string &text)
    {
        std::string encoded;

        for (unsigned char letter : text)
        {
            encoded += std::isalnum(letter) || std::string_view("-._~").find(static_cast<char>(letter)) != std::string_view::npos ? std::string(1, static_cast<char>(letter)) : std::format("%{:02X}", letter);
        }

        return encoded;
    }

    // Only types a browser shows without running anything open in the tab, the uploader picks the type
    // An HTML or SVG file opened on the site itself would run its script with the session of whoever opened it
    bool shown_inline(std::string_view content_type)
    {
        std::string type(content_type.substr(0, content_type.find(';')));

        while (!type.empty() && type.back() == ' ')
        {
            type.pop_back();
        }

        std::ranges::transform(type, type.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        constexpr std::array<std::string_view, 10> kShown = {"image/png", "image/jpeg", "image/gif", "image/webp", "image/avif", "image/bmp",
                                                             "image/x-icon", "image/vnd.microsoft.icon", "text/plain", "application/json"};

        return type.starts_with("audio/") || type.starts_with("video/") || std::ranges::contains(kShown, type);
    }

    // RFC 5987 lets a header carry a name in any language
    std::string disposition(const std::string &name, std::string_view content_type)
    {
        std::string ascii;
        std::string encoded;

        for (unsigned char letter : name)
        {
            ascii += letter < 0x80 ? static_cast<char>(letter) : '_';
            encoded += std::isalnum(letter) || std::string_view("-._~").find(static_cast<char>(letter)) != std::string_view::npos ? std::string(1, static_cast<char>(letter)) : std::format("%{:02X}", letter);
        }

        return std::format("{}; filename=\"{}\"; filename*=UTF-8''{}", shown_inline(content_type) ? "inline" : "attachment", ascii, encoded);
    }

    // Takes the body of an upload into Kura, the file shows up only after its bytes are on the disk
    class Upload : public Exchange, public std::enable_shared_from_this<Upload>
    {
    public:
        Upload(StreamContext context, NewFile file, Settings settings, bool metered, std::shared_ptr<ansekai::storage::Reservation> reservation)
            : context_(context), file_(std::move(file)), settings_(std::move(settings)), metered_(metered), reservation_(std::move(reservation)), size_(reservation_->bytes)
        {
        }

        void write(std::string bytes, std::function<void(bool)> done) override
        {
            ansekai::usage::cpu::Scope cpu(file_.game_id);

            if (failure_ || !start())
            {
                done(false);
                return;
            }

            received_ += bytes.size();

            // Its room was held for the size it named and for so long, more than that is no upload of ours anymore
            if (received_ > size_ || Clock::now() - started_ > time_for(received_))
            {
                failure_ = received_ > size_ ? error_response(413, "file_too_large") : error_response(408, "upload_too_slow");
                done(false);
                return;
            }

            holding_ = std::move(bytes);
            writer_->write(holding_, [self = shared_from_this(), done = std::move(done)](std::expected<void, kura::Error> written)
                           {
                if (!written)
                {
                    self->failure_ = write_failure(written.error());
                }

                done(written.has_value()); });
        }

        void finish(std::function<void(Response)> answer) override
        {
            ansekai::usage::cpu::Scope cpu(file_.game_id);

            if (failure_ || !start())
            {
                answer(ansekai::players::client_cors(*failure_));
                return;
            }

            writer_->finish([self = shared_from_this(), answer = std::move(answer)](std::expected<kura::ObjectInfo, kura::Error> info)
                            {
                if (!info)
                {
                    answer(ansekai::players::client_cors(write_failure(info.error())));
                    return;
                }

                bool accepted = self->context_.blocking.submit(ansekai::core::Lane{"files:" + self->file_.game_id, "game:" + self->file_.game_id}, [returning = ansekai::http::Returning(self->context_.jobs), self, answer, size = static_cast<int64_t>(info->size), etag = info->etag]
                {
                    Response response = self->commit(size, etag);

                    self->context_.loop.post([answer, response] { answer(ansekai::players::client_cors(response)); });
                });

                // The bytes are in the store and no file has them
                if (!accepted)
                {
                    ansekai::storage::refuse_later(self->file_);
                    answer(ansekai::players::client_cors(ansekai::http::busy_response()));
                } });
        }

    private:
        // The time an upload may have taken when so many bytes came
        static Clock::duration time_for(uint64_t bytes)
        {
            return std::min<Clock::duration>(ansekai::storage::kMaxUploadTime, ansekai::storage::kUploadGrace + std::chrono::seconds(bytes / ansekai::storage::kSlowestUpload));
        }

        bool start()
        {
            if (writer_)
            {
                return true;
            }

            auto writer = ansekai::storage::store().put(context_.loop, ansekai::storage::kBucket, file_.object, {.content_type = file_.content_type, .metadata = {}});

            if (!writer)
            {
                failure_ = write_failure(writer.error());
                return false;
            }

            writer_.emplace(std::move(*writer));

            return true;
        }

        // Runs on the thread pool
        Response commit(int64_t size, const std::string &etag)
        {
            File file;
            Commit result = Commit::NotFound;
            bool away = false;

            try
            {
                result = ansekai::storage::commit_file(ansekai::db::thread_connection(), file_, size, etag, settings_, file);
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                std::cerr << "file commit failed: " << error.what() << std::endl;
                away = error.unavailable() || error.too_slow();
            }
            catch (const std::exception &error)
            {
                std::cerr << "file commit failed: " << error.what() << std::endl;
            }

            if (result == Commit::Done)
            {
                if (metered_)
                {
                    ansekai::usage::meter().add_files(file_.game_id, 0, size);
                }

                return {.status = file_.replace ? 200 : 201, .body = json{{"file", ansekai::storage::file_json(file)}}.dump()};
            }

            // Nothing points to the new bytes, they can go with the next sweep
            try
            {
                ansekai::storage::refuse_file(ansekai::db::thread_connection(), file_);
            }
            catch (const std::exception &)
            {
                ansekai::storage::refuse_later(file_);
            }

            if (away)
            {
                return error_response(503, "database_unavailable");
            }

            switch (result)
            {
            case Commit::StorageFull:
                return error_response(403, "storage_full");
            case Commit::TooManyFiles:
                return error_response(403, "too_many_files");
            default:
                return error_response(404, "file_not_found");
            }
        }

        StreamContext context_;
        NewFile file_;
        Settings settings_;
        bool metered_;
        std::optional<kura::ObjectWriter> writer_;
        std::string holding_; // Kura needs the bytes until its callback
        std::optional<Response> failure_;
        std::shared_ptr<ansekai::storage::Reservation> reservation_; // The room it holds until it ends
        uint64_t size_;                                              // What it said it brings
        uint64_t received_ = 0;
        Clock::time_point started_ = Clock::now();
    };

    // Reads a file out of Kura in pieces, a reader keeps its bytes even if the file is replaced meanwhile
    class Download : public Exchange, public std::enable_shared_from_this<Download>
    {
    public:
        Download(StreamContext context, File file, std::optional<Range> range, bool metered)
            : context_(context), file_(std::move(file)), range_(range), metered_(metered)
        {
        }

        void finish(std::function<void(Response)> answer) override
        {
            ansekai::usage::cpu::Scope cpu(file_.game_id);
            std::optional<kura::Range> range;

            if (range_)
            {
                range = kura::Range{range_->offset, range_->length};
            }

            auto reader = ansekai::storage::store().get(context_.loop, ansekai::storage::kBucket, file_.object, range);

            if (!reader)
            {
                answer(ansekai::players::client_cors(error_response(reader.error() == kura::Error::NotFound ? 404 : 500, reader.error() == kura::Error::NotFound ? "file_not_found" : "storage_failed")));
                return;
            }

            uint64_t length = reader->remaining();
            Response response{.status = range_ ? 206 : 200, .content_type = file_.content_type, .length = length};

            response.headers.emplace_back("ETag", "\"" + file_.etag + "\"");
            response.headers.emplace_back("Accept-Ranges", "bytes");
            response.headers.emplace_back("Cache-Control", file_.access == "public" ? "public, max-age=3600" : "private, max-age=0");
            response.headers.emplace_back("Content-Disposition", disposition(file_.name, file_.content_type));
            response.headers.emplace_back("X-Content-Type-Options", "nosniff");
            // Whatever a file is, the browser opens it on an origin of its own and runs no script of it
            response.headers.emplace_back("Content-Security-Policy", "sandbox");
            // The address of a file of the panel holds its ticket, no page it leads to learns it
            response.headers.emplace_back("Referrer-Policy", "no-referrer");

            if (range_)
            {
                response.headers.emplace_back("Content-Range", std::format("bytes {}-{}/{}", range_->offset, range_->offset + range_->length - 1, file_.size));
            }

            reader_.emplace(std::move(*reader));
            answer(ansekai::players::client_cors(std::move(response)));
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            ansekai::usage::cpu::Scope cpu(file_.game_id);

            buffer_.resize(kReadPiece);

            reader_->read(std::span<char>(buffer_.data(), buffer_.size()), [self = shared_from_this(), piece = std::move(piece)](std::expected<std::size_t, kura::Error> count)
                          {
                if (!count || *count == 0)
                {
                    piece({});
                    return;
                }

                if (self->metered_)
                {
                    ansekai::usage::meter().add_files(self->file_.game_id, static_cast<int64_t>(*count), 0);
                }

                piece(std::string_view(self->buffer_.data(), *count)); });
        }

    private:
        StreamContext context_;
        File file_;
        std::optional<Range> range_;
        bool metered_;
        std::optional<kura::ObjectReader> reader_;
        std::string buffer_;
    };

    // Who sends an upload or a download, a game key or the panel
    struct Caller
    {
        std::string game_id;
        Settings settings;
        std::optional<Player> player; // A signed in player of a game client
        bool panel = false;
        bool metered = false; // Only the traffic of game clients costs money
        std::optional<GameAccess> access = std::nullopt; // Of a game client, its answers say where the module wants it
    };

    // The answer of an upload or a download tells a client where the module wants its bytes, like every other call does
    class Hinted : public Exchange
    {
    public:
        Hinted(std::shared_ptr<Exchange> inner, GameAccess access) : inner_(std::move(inner)), access_(std::move(access))
        {
        }

        void write(std::string bytes, std::function<void(bool)> done) override
        {
            inner_->write(std::move(bytes), std::move(done));
        }

        void finish(std::function<void(Response)> answer) override
        {
            inner_->finish([answer = std::move(answer), access = access_](Response response) { answer(named(std::move(response), access)); });
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            inner_->read(std::move(piece));
        }

    private:
        std::shared_ptr<Exchange> inner_;
        GameAccess access_;
    };

    std::shared_ptr<Exchange> hinted(std::shared_ptr<Exchange> exchange, const std::optional<GameAccess> &access)
    {
        return access ? std::make_shared<Hinted>(std::move(exchange), *access) : exchange;
    }

    // A game client sends its key, the panel sends its cookie and the id of the game
    std::expected<Caller, Response> caller_of(const Request &request, const std::string &panel_game)
    {
        auto &database = ansekai::db::thread_connection();
        std::string_view key = request.header("X-Ansekai-Key");
        std::string query_key = key.empty() ? request.query_value("key") : std::string();

        if (!key.empty() || !query_key.empty())
        {
            auto access = ansekai::players::find_access(database, key.empty() ? std::string_view(query_key) : key, "storage");

            if (!access)
            {
                return std::unexpected(error_response(401, "invalid_key"));
            }

            // HTTP stays open for the bytes whatever the module wants, a signed link or a first file of a client come this way
            if (Response stop = ansekai::players::check_gate(*access, request.peer, ""); stop.status != 0)
            {
                return std::unexpected(stop);
            }

            Caller caller{access->game_id, ansekai::storage::parse_settings(access->settings), std::nullopt, false, true, *access};

            if (auto failed = session_of(access->game_id, ansekai::players::request_token(request), caller.player))
            {
                return std::unexpected(*failed);
            }

            return caller;
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return std::unexpected(error_response(401, "invalid_key"));
        }

        // On a node the ticket of the main names the one game it opens
        if (auto ticket = ansekai::network::homes::read_ticket(request); ansekai::site::settings()->role == "node" && (!ticket || ticket->game != panel_game))
        {
            return std::unexpected(error_response(404, "game_not_found"));
        }

        auto detail = is_uuid(panel_game) ? ansekai::games::find_game(database, user->id, panel_game) : std::nullopt;

        if (!detail)
        {
            return std::unexpected(error_response(404, "game_not_found"));
        }

        // The main only keeps the name of a game on another server, its files live there
        auto home = database.query("SELECT home FROM games WHERE id = $1 AND home <> '' AND home <> (SELECT node_name FROM site_settings)", {detail->id});

        if (!home.empty())
        {
            return std::unexpected(Response{.status = 421, .body = json{{"error", "wrong_home"}, {"home", ansekai::network::url_of(*home.front()[0])}}.dump()});
        }

        return Caller{detail->id, ansekai::storage::parse_settings(detail->storage.settings), std::nullopt, true, false};
    }

    std::expected<std::shared_ptr<Exchange>, Response> open_upload(const Request &request, uint64_t body_size, StreamContext context)
    {
        ansekai::usage::cpu::Scope cpu;

        auto refuse = [](Response response)
        { return std::unexpected(ansekai::players::client_cors(std::move(response))); };
        auto caller = caller_of(request, request.query_value("gameId"));

        if (!caller)
        {
            return refuse(caller.error());
        }

        auto &database = ansekai::db::thread_connection();
        NewFile file;

        file.game_id = caller->game_id;
        file.name = request.query_value("name");
        file.access = request.query_value("access");

        auto folder = ansekai::storage::clean_folder(request.query_value("folder"));

        if (!folder)
        {
            return refuse(error_response(400, "invalid_folder"));
        }

        file.folder = *folder;
        std::string replace = request.query_value("id");

        file.content_type = std::string(request.header("Content-Type"));

        if (file.content_type.empty())
        {
            file.content_type = "application/octet-stream";
        }

        if (!caller->panel)
        {
            if (!caller->player)
            {
                return refuse(error_response(401, "not_signed_in"));
            }

            if (!caller->settings.player_uploads)
            {
                return refuse(error_response(403, "uploads_disabled"));
            }

            file.owner_id = caller->player->id;
        }
        else if (auto stopped = ansekai::games::refuse_stopped(database, caller->game_id))
        {
            return refuse(std::move(*stopped));
        }
        else if (std::string player = request.query_value("playerId"); !player.empty())
        {
            // The panel can put a file in the name of a player
            if (!is_uuid(player) || database.query("SELECT 1 FROM players WHERE id = $1 AND game_id = $2", {player, caller->game_id}).empty())
            {
                return refuse(error_response(404, "player_not_found"));
            }

            file.owner_id = player;
        }

        if (!ansekai::storage::valid_content_type(file.content_type))
        {
            return refuse(error_response(400, "invalid_content_type"));
        }

        int64_t old_size = 0;

        if (!replace.empty())
        {
            auto old = is_uuid(replace) ? ansekai::storage::find_file(database, replace) : std::nullopt;

            if (!old || old->game_id != caller->game_id || (!caller->panel && old->owner_id != file.owner_id))
            {
                return refuse(error_response(404, "file_not_found"));
            }

            file.id = old->id;
            file.replace = true;
            file.owner_id = old->owner_id;
            old_size = old->size;

            // A player who replaces stays the owner, so only the player's own files reach here
            if (!caller->panel)
            {
                file.owner_id = caller->player->id;
            }
        }

        if (file.access.empty())
        {
            file.access = caller->settings.default_access;
        }

        if ((!file.replace || !file.name.empty()) && !ansekai::storage::valid_name(file.name))
        {
            return refuse(error_response(400, "invalid_file_name"));
        }

        if (!ansekai::storage::known_access(file.access))
        {
            return refuse(error_response(400, "invalid_access"));
        }

        if (body_size > static_cast<uint64_t>(std::max<int64_t>(ansekai::storage::max_file_size(database, caller->game_id, caller->settings), 0)))
        {
            return refuse(error_response(413, "file_too_large"));
        }

        // A look before the bytes come, the commit checks again inside its transaction. The disk is never filled to the last byte, the store needs
        // the rest for its log; the uploads on their way hold their room too. The cache on disk isn't counted here, the commit makes room in it
        const auto used = database.query("SELECT u.storage_bytes + u.file_bytes, u.plan, u.id FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {caller->game_id}).front();
        std::string refusal;
        auto reservation = ansekai::storage::reserve(body_size, *used[2], std::stoll(*used[0]) - old_size, ansekai::usage::account_limit(database, *used[2], *used[1]), refusal);

        if (!reservation)
        {
            return refuse(refusal == "disk_full" ? error_response(507, "disk_full") : error_response(403, "storage_full"));
        }

        return hinted(std::make_shared<Upload>(context, ansekai::storage::begin_file(database, std::move(file)), caller->settings, caller->metered, std::move(reservation)),
                      caller->access);
    }

    std::expected<std::shared_ptr<Exchange>, Response> open_download(const Request &request, uint64_t, StreamContext context)
    {
        ansekai::usage::cpu::Scope cpu;

        auto refuse = [](Response response)
        { return std::unexpected(ansekai::players::client_cors(std::move(response))); };
        auto &database = ansekai::db::thread_connection();
        std::string id = request.query_value("id");
        auto file = is_uuid(id) ? ansekai::storage::find_file(database, id) : std::nullopt;

        if (!file)
        {
            return refuse(error_response(404, "file_not_found"));
        }

        std::string signature = request.query_value("signature");
        bool metered = true;
        std::optional<GameAccess> access;

        // A signed link is enough on its own, an img tag can't send headers
        if (signature.empty() || !ansekai::storage::signature_valid(database, *file, request.query_value("expires"), signature))
        {
            if (!signature.empty())
            {
                return refuse(error_response(403, "link_expired"));
            }

            auto caller = caller_of(request, file->game_id);

            if (!caller)
            {
                return refuse(caller.error());
            }

            if (caller->game_id != file->game_id || (!caller->panel && !readable(*file, caller->player)))
            {
                return refuse(error_response(404, "file_not_found"));
            }

            metered = caller->metered;
            access = caller->access;
        }
        else
        {
            // A link proves which file, it doesn't skip the game: a stopped game, its overage limit and the addresses and rates it set for its files
            // hold for a link too, a link that went around would bill the game past all of them
            access = ansekai::players::find_access_by_id(database, file->game_id, "storage");

            if (!access)
            {
                return refuse(error_response(404, "file_not_found"));
            }

            if (Response stop = ansekai::players::check_gate(*access, request.peer, ""); stop.status != 0)
            {
                return refuse(std::move(stop));
            }
        }

        if (std::string_view tag = request.header("If-None-Match"); !tag.empty() && tag == "\"" + file->etag + "\"")
        {
            return refuse({.status = 304, .headers = {{"ETag", "\"" + file->etag + "\""}}});
        }

        bool invalid = false;
        auto range = parse_range(request.header("Range"), static_cast<uint64_t>(file->size), invalid);

        if (invalid)
        {
            return refuse({.status = 416, .body = R"({"error":"invalid_range"})", .headers = {{"Content-Range", std::format("bytes */{}", file->size)}}});
        }

        return hinted(std::make_shared<Download>(context, std::move(*file), range, metered), access);
    }

    // The panel: the owner of the game reaches every file
    std::optional<ansekai::games::GameDetail> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id))
        {
            return std::nullopt;
        }

        return ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id);
    }

    Response panel_list(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        std::string player = request.query_value("playerId");
        std::string after = request.query_value("after");
        auto folder = ansekai::storage::clean_folder(request.query_value("folder"));

        if ((!player.empty() && !is_uuid(player)) || (!after.empty() && !is_uuid(after)) || !folder)
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto owner = player.empty() ? std::nullopt : std::optional(player);
        auto page = ansekai::storage::list_files(database, game->id, owner, folder, after, kDefaultPageSize);
        json files = json::array();
        json folders = json::array();

        for (const File &file : page.files)
        {
            files.push_back(ansekai::storage::file_json(file));
        }

        // The next pages only bring more files, the folders came with the first one
        if (after.empty())
        {
            for (const auto &child : ansekai::storage::list_folders(database, game->id, owner, *folder))
            {
                folders.push_back(ansekai::storage::folder_json(child));
            }
        }

        const auto totals = database.query("SELECT count(*), COALESCE(sum(size), 0) FROM storage_files WHERE game_id = $1", {game->id}).front();

        return {.body = json{{"files", files},
                             {"folders", folders},
                             {"folder", *folder},
                             {"next", page.next.empty() ? json(nullptr) : json(page.next)},
                             {"count", std::stoll(*totals[0])},
                             {"bytes", std::stoll(*totals[1])}}
                            .dump()};
    }

    Response panel_change(const Request &request, const std::function<Response(const ansekai::games::GameDetail &, const File &, const json &)> &run)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        auto file = file_of(game->id, {{"id", text_field(body, "fileId")}});

        if (!file)
        {
            return error_response(404, "file_not_found");
        }

        return run(*game, *file, body);
    }

    // Folders of the panel, a path with everything inside it
    Response folder_call(const Request &request, const std::function<Response(const std::string &, const json &)> &run)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        return run(game->id, body);
    }

    Response change_settings(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto uploads = body.find("playerUploads");
        auto size = body.find("maxFileSize");
        auto count = body.find("maxFilesPerPlayer");
        std::string access = text_field(body, "defaultAccess");
        std::string road = body.contains("fileRoad") ? text_field(body, "fileRoad") : "auto";

        if (!ansekai::storage::known_file_road(road) || uploads == body.end() || !uploads->is_boolean() || size == body.end() || !size->is_number_integer() || size->get<int64_t>() < 1000 ||
            size->get<int64_t>() > kMaxSettingFileSize || count == body.end() || !count->is_number_integer() || count->get<int64_t>() < 1 ||
            count->get<int64_t>() > 10000 || !ansekai::storage::known_access(access))
        {
            return error_response(400, "invalid_settings");
        }

        json settings = {{"playerUploads", *uploads}, {"maxFileSize", *size}, {"defaultAccess", access}, {"maxFilesPerPlayer", *count}, {"fileRoad", road}};
        std::string game = text_field(body, "gameId");

        if (!is_uuid(game) || !ansekai::games::set_module_settings(ansekai::db::thread_connection(), user->id, game, "storage", settings.dump()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }
} // namespace

/**
 * Run a call of a game client
 */
Response ansekai::storage::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token)
{
    std::optional<Player> player;

    if (auto failed = session_of(access.game_id, token, player))
    {
        return *failed;
    }

    auto &database = ansekai::db::thread_connection();

    if (method == "storage.list")
    {
        if (!player)
        {
            return error_response(401, "not_signed_in");
        }

        std::string other = text_field(params, "playerId");
        std::string after = text_field(params, "after");

        if ((!other.empty() && !is_uuid(other)) || (!after.empty() && !is_uuid(after)))
        {
            return error_response(400, "invalid_request");
        }

        std::optional<std::string> folder;

        if (!folder_param(params, folder))
        {
            return error_response(400, "invalid_folder");
        }

        std::string owner = other.empty() ? player->id : other;
        bool shared_only = owner != player->id;
        auto page = list_files(database, access.game_id, owner, folder, after, page_size(params), shared_only);
        auto folders = folder && after.empty() ? list_folders(database, access.game_id, owner, *folder, shared_only) : std::vector<Folder>();

        return page_json(page, [&player](const File &file)
                         { return readable(file, player); }, folders);
    }

    if (method != "storage.info" && method != "storage.url" && method != "storage.update" && method != "storage.delete")
    {
        return error_response(404, "unknown_method");
    }

    if (!is_uuid(text_field(params, "id")))
    {
        return error_response(400, "invalid_file");
    }

    auto file = file_of(access.game_id, params);

    if (!file || !readable(*file, player))
    {
        return error_response(404, "file_not_found");
    }

    if (method == "storage.info")
    {
        return {.body = json{{"file", file_json(*file)}}.dump()};
    }

    if (method == "storage.url")
    {
        return url_json(*file, params);
    }

    if (!player || player->id != file->owner_id)
    {
        return error_response(403, "not_your_file");
    }

    if (method == "storage.update")
    {
        return update_json(access.game_id, *file, params);
    }

    delete_file(database, access.game_id, file->id);

    return {.body = "{}"};
}

/**
 * Run a call of a plugin
 */
Response ansekai::storage::server_call(const GameAccess &access, std::string_view method, const json &params)
{
    auto &database = ansekai::db::thread_connection();

    if (method == "storage.list")
    {
        std::string owner = text_field(params, "playerId");
        std::string after = text_field(params, "after");

        if ((!owner.empty() && !is_uuid(owner)) || (!after.empty() && !is_uuid(after)))
        {
            return error_response(400, "invalid_request");
        }

        std::optional<std::string> folder;

        if (!folder_param(params, folder))
        {
            return error_response(400, "invalid_folder");
        }

        auto owner_id = owner.empty() ? std::nullopt : std::optional(owner);
        auto page = list_files(database, access.game_id, owner_id, folder, after, page_size(params));
        auto folders = folder && after.empty() ? list_folders(database, access.game_id, owner_id, *folder) : std::vector<Folder>();

        return page_json(page, [](const File &)
                         { return true; }, folders);
    }

    auto file = file_of(access.game_id, params);

    if (!file)
    {
        return error_response(404, "file_not_found");
    }

    if (method == "storage.info")
    {
        return {.body = json{{"file", file_json(*file)}}.dump()};
    }

    if (method == "storage.url")
    {
        return url_json(*file, params);
    }

    if (method == "storage.update")
    {
        return update_json(access.game_id, *file, params);
    }

    if (method == "storage.delete")
    {
        delete_file(database, access.game_id, file->id);

        return {.body = "{}"};
    }

    return error_response(404, "unknown_method");
}

/**
 * A file over a WebSocket or a stream of WebTransport
 */
std::expected<std::shared_ptr<Exchange>, Response> ansekai::storage::open_tunnel(std::string_view head, const std::string &peer, bool secure, StreamContext context,
                                                                                uint64_t &body_size)
{
    json value = ansekai::core::parse_json(head);

    if (!value.is_object())
    {
        return std::unexpected(error_response(400, "bad_request"));
    }

    auto text = [&value](const char *name)
    {
        auto found = value.find(name);

        return found != value.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    auto number = [&value](const char *name) -> std::optional<uint64_t>
    {
        auto found = value.find(name);

        return found != value.end() && found->is_number_unsigned() ? std::optional<uint64_t>(found->get<uint64_t>()) : std::nullopt;
    };

    // The same request HTTP would bring, so the same checks, limits and counts hold
    std::string method = text("method");
    std::string query;
    auto add = [&query](std::string_view name, const std::string &field)
    {
        query += (query.empty() ? "?" : "&") + std::string(name) + "=" + url_encode(field);
    };
    std::string lines;

    // A value that breaks a line could add a header of its own
    for (const char *field : {"key", "token", "contentType"})
    {
        if (text(field).find_first_of("\r\n") != std::string::npos)
        {
            return std::unexpected(error_response(400, "bad_request"));
        }
    }

    if (method == "upload")
    {
        auto size = number("size");

        if (!size)
        {
            return std::unexpected(error_response(400, "invalid_size"));
        }

        if (*size > ansekai::http::kMaxBodySize)
        {
            return std::unexpected(error_response(413, "file_too_large"));
        }

        for (const char *field : {"name", "access", "folder", "id"})
        {
            if (!text(field).empty() || std::string_view(field) == "name")
            {
                add(field, text(field));
            }
        }

        body_size = *size;
        lines = "POST /api/storage/upload" + query + " HTTP/1.1\r\nContent-Length: " + std::to_string(*size) + "\r\n";

        if (!text("contentType").empty())
        {
            lines += "Content-Type: " + text("contentType") + "\r\n";
        }
    }
    else if (method == "download")
    {
        add("id", text("id"));
        body_size = 0;
        lines = "GET /api/storage/file" + query + " HTTP/1.1\r\n";

        auto offset = number("offset").value_or(0);
        auto length = number("length").value_or(0);

        if (offset > 0 || length > 0)
        {
            lines += "Range: bytes=" + std::to_string(offset) + "-" + (length > 0 ? std::to_string(offset + length - 1) : "") + "\r\n";
        }
    }
    else
    {
        return std::unexpected(error_response(400, "unknown_method"));
    }

    lines += "Host: tunnel\r\nX-Ansekai-Key: " + text("key") + "\r\n";

    if (!text("token").empty())
    {
        lines += "Authorization: Bearer " + text("token") + "\r\n";
    }

    lines += "\r\n";

    Request request;
    uint64_t declared = 0;

    if (ansekai::http::parse_head(lines, request, declared).status != ansekai::http::ParseStatus::Done)
    {
        return std::unexpected(error_response(400, "bad_request"));
    }

    request.peer = peer;
    request.secure = secure;

    if (auto stop = ansekai::site::gate(request))
    {
        return std::unexpected(*stop);
    }

    return method == "upload" ? open_upload(request, body_size, context) : open_download(request, 0, context);
}

/**
 * Add the routes of /api/storage and /api/game/storage
 */
void ansekai::storage::add_routes(Router &router)
{
    auto add = [&router](const char *path, const char *method)
    {
        std::string name = method;

        ansekai::players::add_client_route(router, "POST", path, [name](const Request &request)
                                           { return http_call(request, name); });
    };

    add("/api/storage/info", "storage.info");
    add("/api/storage/list", "storage.list");
    add("/api/storage/url", "storage.url");
    add("/api/storage/update", "storage.update");
    add("/api/storage/delete", "storage.delete");

    router.add_stream("POST", "/api/storage/upload", open_upload);
    router.add_stream("GET", "/api/storage/file", open_download);
    ansekai::players::add_client_preflight(router, "/api/storage/upload");
    ansekai::players::add_client_preflight(router, "/api/storage/file");

    router.add("GET", "/api/game/storage", [](const Request &request)
               { return panel_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/storage/settings", [](const Request &request)
               { return change_settings(request); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/update", [](const Request &request)
               { return panel_change(request, [](const auto &game, const File &file, const json &body)
                                     { return update_json(game.id, file, body); }); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/delete", [](const Request &request)
               { return panel_change(request, [](const auto &game, const File &file, const json &)
                                     {
            delete_file(ansekai::db::thread_connection(), game.id, file.id);

            return Response{.body = "{}"}; }); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/folder", [](const Request &request)
               { return folder_call(request, [](const std::string &game, const json &body)
                                    {
            auto path = clean_folder(text_field(body, "path"));

            if (!path || path->empty())
            {
                return error_response(400, "invalid_folder");
            }

            if (!make_folder(ansekai::db::thread_connection(), game, *path))
            {
                return error_response(403, "too_many_folders");
            }

            return Response{.status = 201, .body = json{{"path", *path}}.dump()}; }); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/folder/move", [](const Request &request)
               { return folder_call(request, [](const std::string &game, const json &body)
                                    {
            auto from = clean_folder(text_field(body, "from"));
            auto to = clean_folder(text_field(body, "to"));

            if (!from || !to || !move_folder(ansekai::db::thread_connection(), game, *from, *to))
            {
                return error_response(400, "invalid_folder");
            }

            return Response{.body = json{{"path", *to}}.dump()}; }); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/folder/delete", [](const Request &request)
               { return folder_call(request, [](const std::string &game, const json &body)
                                    {
            auto path = clean_folder(text_field(body, "path"));

            if (!path || path->empty())
            {
                return error_response(400, "invalid_folder");
            }

            return Response{.body = json{{"files", delete_folder(ansekai::db::thread_connection(), game, *path)}}.dump()}; }); }, RouteMode::Blocking);

    router.add("POST", "/api/game/storage/url", [](const Request &request)
               { return panel_change(request, [](const auto &, const File &file, const json &body)
                                     { return url_json(file, body); }); }, RouteMode::Blocking);
}

/**
 * Where the bytes of files of a game client go
 */
std::string ansekai::storage::file_road(const GameAccess &access)
{
    return file_road(parse_settings(access.settings), access.mode);
}
