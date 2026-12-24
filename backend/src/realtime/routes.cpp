#include "ansekai/realtime/routes.hpp"

#include "ansekai/auth/routes.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/routes.hpp"
#include "ansekai/realtime/realtime.hpp"
#include "ansekai/rooms/watch.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/**
 * Usings
 */
using ansekai::core::is_uuid;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::players::GameAccess;
using ansekai::players::Player;
using ansekai::players::SessionState;
using ansekai::realtime::Access;
using ansekai::realtime::Change;
using ansekai::realtime::Channel;
using ansekai::realtime::Child;
using ansekai::realtime::HeldChanges;
using ansekai::realtime::Missed;
using ansekai::realtime::Node;
using ansekai::realtime::Rules;
using ansekai::realtime::Write;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxValueSize = 4 * 1024; // Big values belong in smaller paths
constexpr std::size_t kMaxRules = 200;
constexpr int kDefaultPage = 100;
constexpr int kMaxPage = 200;
constexpr int kTreePart = 200;
constexpr int kScanBatch = 200;   // Paths one query of a page reads, whatever the limit: a limit of one would make a query of each path
constexpr int kMaxScanned = 2000; // Paths a page looks through for ones the player can read, past them it gives a sealed cursor
constexpr std::size_t kMaxCursorSize = 1024;

namespace
{
    const char *access_name(Access access)
    {
        switch (access)
        {
        case Access::Players:
            return "players";
        case Access::Shared:
            return "shared";
        case Access::Server:
            return "server";
        case Access::Public:
            break;
        }

        return "public";
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    json node_json(const Node &node, Access access)
    {
        return {{"path", node.path},
                {"value", ansekai::core::stored_json(node.value)},
                {"version", node.version},
                {"updatedAt", node.updated_at},
                {"access", access_name(access)}};
    }

    // Empty version means that the client didn't ask for a check
    bool read_version(const json &params, std::optional<int64_t> &version)
    {
        auto field = params.find("version");

        if (field == params.end() || field->is_null())
        {
            return true;
        }

        if (!field->is_number_integer() || field->get<int64_t>() < 0)
        {
            return false;
        }

        version = field->get<int64_t>();

        return true;
    }

    bool can_read(Access access, bool signed_in)
    {
        return access == Access::Public || (signed_in && access != Access::Server);
    }

    thread_local std::vector<std::function<void()>> *t_held = nullptr;
    thread_local std::vector<std::function<void()>> t_held_changes;
    thread_local std::vector<std::function<void()>> t_held_last;

    // Listeners hear it only after the write is safe, a module that is closed to clients stays quiet
    void announce(const std::string &game_id, const Rules &rules, bool sdk_access, const Change &change, int64_t written)
    {
        auto tell = [game_id, rules, sdk_access, change, written]
        {
            ansekai::usage::meter().add_write(game_id, written);

            // Servers that keep copies for rooms of the game hear it too, whatever clients may do
            ansekai::rooms::watch::changed(game_id, change);

            if (sdk_access)
            {
                std::string text = ansekai::realtime::change_text(change);
                int reached = ansekai::realtime::hub().publish(game_id, change.path, ansekai::realtime::reader_of(rules.access_of(change.path)), text);

                ansekai::usage::meter().add_read(game_id, static_cast<int64_t>(text.size()) * reached);
            }
        };

        if (t_held != nullptr)
        {
            t_held->push_back(std::move(tell));
        }
        else
        {
            tell();
        }
    }

    Response write_value(const std::string &game_id, const Rules &rules, bool sdk_access, const std::string &path, const json &params)
    {
        auto value = params.find("value");

        if (value == params.end() || !ansekai::data::storable(*value))
        {
            return error_response(400, "invalid_value");
        }

        std::optional<int64_t> version;

        if (!read_version(params, version))
        {
            return error_response(400, "invalid_version");
        }

        std::string text = value->dump();

        if (text.size() > kMaxValueSize)
        {
            return error_response(413, "value_too_large");
        }

        Node node;

        switch (ansekai::realtime::set_node(ansekai::db::thread_connection(), game_id, path, text, version, node))
        {
        case Write::VersionConflict:
            return error_response(409, "version_conflict");
        case Write::TooManyPaths:
            return error_response(403, "too_many_paths");
        case Write::StorageFull:
            return error_response(403, "storage_full");
        case Write::Done:
            break;
        }

        announce(game_id, rules, sdk_access, {node.version, path, text}, static_cast<int64_t>(path.size() + node.value.size()));

        return {.body = json{{"node", node_json(node, rules.access_of(path))}}.dump()};
    }

    Response remove_value(const std::string &game_id, const Rules &rules, bool sdk_access, const std::string &path, const json &params)
    {
        std::optional<int64_t> version;

        if (!read_version(params, version))
        {
            return error_response(400, "invalid_version");
        }

        auto revision = ansekai::realtime::delete_node(ansekai::db::thread_connection(), game_id, path, version);

        if (!revision)
        {
            return error_response(version ? 409 : 404, version ? "version_conflict" : "path_not_found");
        }

        announce(game_id, rules, sdk_access, {*revision, path, std::nullopt}, 0);

        return {.body = "{}"};
    }

    std::string hex_of(std::string_view bytes)
    {
        constexpr std::string_view digits = "0123456789abcdef";
        std::string text;

        for (unsigned char byte : bytes)
        {
            text += digits[byte >> 4];
            text += digits[byte & 15];
        }

        return text;
    }

    std::optional<std::string> bytes_of(std::string_view hex)
    {
        auto value = [](char digit) { return digit >= '0' && digit <= '9' ? digit - '0' : digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1; };
        std::string bytes;

        if (hex.size() % 2 != 0)
        {
            return std::nullopt;
        }

        for (std::size_t index = 0; index < hex.size(); index += 2)
        {
            int high = value(hex[index]);
            int low = value(hex[index + 1]);

            if (high < 0 || low < 0)
            {
                return std::nullopt;
            }

            bytes += static_cast<char>(high * 16 + low);
        }

        return bytes;
    }

    // The key of the sealed cursors of a game, from the secret of its tokens: a new secret ends the cursors with the tokens
    std::string cursor_key(const GameAccess &access)
    {
        std::string secret = ansekai::players::token_settings(ansekai::db::thread_connection(), access.game_id).keys.secret;
        unsigned char key[32];
        unsigned int size = sizeof(key);
        std::string_view label = "realtime cursor";

        HMAC(EVP_sha256(), secret.data(), static_cast<int>(secret.size()), reinterpret_cast<const unsigned char *>(label.data()), label.size(), key,
             &size);

        return {reinterpret_cast<const char *>(key), size};
    }

    // A cursor that stops on a path the player can't read: the path is sealed, so the page can go on from there without naming it.
    // It is bound to the game and the prefix it was made for
    std::string seal_cursor(const std::string &key, const std::string &game_id, const std::string &prefix, const std::string &path)
    {
        std::string nonce(12, '\0');

        RAND_bytes(reinterpret_cast<unsigned char *>(nonce.data()), static_cast<int>(nonce.size()));

        std::string aad = game_id + "\n" + prefix;
        std::string sealed(path.size() + 16, '\0');
        int written = 0;
        EVP_CIPHER_CTX *context = EVP_CIPHER_CTX_new();

        EVP_EncryptInit_ex(context, EVP_aes_256_gcm(), nullptr, reinterpret_cast<const unsigned char *>(key.data()), reinterpret_cast<const unsigned char *>(nonce.data()));
        EVP_EncryptUpdate(context, nullptr, &written, reinterpret_cast<const unsigned char *>(aad.data()), static_cast<int>(aad.size()));
        EVP_EncryptUpdate(context, reinterpret_cast<unsigned char *>(sealed.data()), &written, reinterpret_cast<const unsigned char *>(path.data()), static_cast<int>(path.size()));
        EVP_EncryptFinal_ex(context, reinterpret_cast<unsigned char *>(sealed.data()) + written, &written);
        EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_GET_TAG, 16, sealed.data() + path.size());
        EVP_CIPHER_CTX_free(context);

        return "~" + hex_of(nonce + sealed);
    }

    std::optional<std::string> open_cursor(const std::string &key, const std::string &game_id, const std::string &prefix, const std::string &cursor)
    {
        auto bytes = cursor.size() > 1 && cursor.size() <= kMaxCursorSize ? bytes_of(std::string_view(cursor).substr(1)) : std::nullopt;

        if (!bytes || bytes->size() < 12 + 16)
        {
            return std::nullopt;
        }

        std::string aad = game_id + "\n" + prefix;
        std::size_t size = bytes->size() - 12 - 16;
        std::string path(size, '\0');
        int written = 0;
        EVP_CIPHER_CTX *context = EVP_CIPHER_CTX_new();
        auto data = reinterpret_cast<const unsigned char *>(bytes->data());

        EVP_DecryptInit_ex(context, EVP_aes_256_gcm(), nullptr, reinterpret_cast<const unsigned char *>(key.data()), data);
        EVP_DecryptUpdate(context, nullptr, &written, reinterpret_cast<const unsigned char *>(aad.data()), static_cast<int>(aad.size()));
        EVP_DecryptUpdate(context, reinterpret_cast<unsigned char *>(path.data()), &written, data + 12, static_cast<int>(size));
        EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_TAG, 16, const_cast<unsigned char *>(data + 12 + size));
        bool good = EVP_DecryptFinal_ex(context, reinterpret_cast<unsigned char *>(path.data()) + written, &written) == 1;
        EVP_CIPHER_CTX_free(context);

        return good && ansekai::realtime::valid_path(path) ? std::optional(path) : std::nullopt;
    }

    // Everything that the player can read at and under a path, one page of it
    // The cursor is the last path the player can read: one of a path it can't read would name it, and a page of one would name them all.
    // A query reads a batch of paths whatever the limit, and a page looks through a bounded number of them: past it the cursor is sealed
    json read_page(const GameAccess &access, const Rules &rules, const std::string &prefix, const std::string &after, int limit, bool signed_in)
    {
        json entries = json::array();
        std::string cursor = after; // The last path looked at
        bool more = true;
        int scanned = 0;

        while (more && static_cast<int>(entries.size()) < limit && scanned < kMaxScanned)
        {
            auto nodes = ansekai::realtime::list_nodes(ansekai::db::thread_connection(), access.game_id, prefix, cursor, kScanBatch + 1);

            more = static_cast<int>(nodes.size()) > kScanBatch;

            if (more)
            {
                nodes.resize(kScanBatch);
            }

            for (std::size_t index = 0; index < nodes.size(); index++)
            {
                const Node &node = nodes[index];

                cursor = node.path;
                scanned += 1;

                if (Access node_access = rules.access_of(node.path); can_read(node_access, signed_in))
                {
                    entries.push_back(node_json(node, node_access));

                    // A full page with paths after it in this batch: there is more, from this one on
                    if (static_cast<int>(entries.size()) == limit)
                    {
                        more = more || index + 1 < nodes.size();
                        break;
                    }
                }
            }
        }

        json page = {{"entries", entries}};

        // A full page ends on a path the player reads, one cut by the bound may end on one it doesn't
        if (!more)
        {
            page["next"] = nullptr;
        }
        else if (static_cast<int>(entries.size()) == limit)
        {
            page["next"] = cursor;
        }
        else
        {
            page["next"] = seal_cursor(cursor_key(access), access.game_id, prefix, cursor);
        }

        return page;
    }

    bool valid_prefix(const std::string &prefix)
    {
        return prefix.empty() || ansekai::realtime::valid_path(prefix);
    }

    // The calls of a live connection
    Response live_call(const GameAccess &access, const Rules &rules, std::string_view method, const json &params, bool signed_in, Channel &channel)
    {
        auto &database = ansekai::db::thread_connection();

        channel.set_player(signed_in);

        if (method == "realtime.ping")
        {
            return {.body = json{{"revision", ansekai::realtime::current_revision(database, access.game_id)}}.dump()};
        }

        std::string path = text_field(params, "path");

        if (!valid_prefix(path))
        {
            return error_response(400, "invalid_path");
        }

        if (method == "realtime.unsubscribe")
        {
            channel.unsubscribe(path);

            return {.body = "{}"};
        }

        // The channel listens first, a write during the read can only arrive twice and never go missing
        if (!channel.subscribe(path))
        {
            return error_response(403, "too_many_subscriptions");
        }

        int64_t revision = ansekai::realtime::current_revision(database, access.game_id);
        json page = read_page(access, rules, path, "", kMaxPage, signed_in);

        page["revision"] = revision;

        return {.body = page.dump()};
    }

    Response open_call(const GameAccess &access, const Rules &rules, std::string_view method, const json &params, bool signed_in, Response no_player)
    {
        auto &database = ansekai::db::thread_connection();

        if (method == "realtime.sync")
        {
            auto since = params.find("since");

            if (since == params.end() || !since->is_number_integer() || since->get<int64_t>() < 0)
            {
                return error_response(400, "invalid_revision");
            }

            Missed missed = ansekai::realtime::missed_changes(database, access.game_id, since->get<int64_t>());
            json changes = json::array();

            for (const Change &change : missed.changes)
            {
                if (can_read(rules.access_of(change.path), signed_in))
                {
                    changes.push_back(json::parse(ansekai::realtime::change_text(change)));
                }
            }

            return {.body = json{{"revision", missed.revision}, {"reset", missed.reset}, {"changes", changes}}.dump()};
        }

        if (method == "realtime.list")
        {
            std::string path = text_field(params, "path");
            std::string after = text_field(params, "after");
            auto limit = params.find("limit");

            // A sealed cursor stopped on a path the player can't read, it opens only for this game and this prefix
            if (after.starts_with('~'))
            {
                auto opened = open_cursor(cursor_key(access), access.game_id, path, after);

                if (!opened || !valid_prefix(path))
                {
                    return error_response(400, "invalid_cursor");
                }

                after = *opened;
            }

            if (!valid_prefix(path) || !valid_prefix(after))
            {
                return error_response(400, "invalid_path");
            }

            if (limit != params.end() && (!limit->is_number_integer() || limit->get<int64_t>() < 1))
            {
                return error_response(400, "invalid_limit");
            }

            int size = limit == params.end() ? kDefaultPage : static_cast<int>(std::min<int64_t>(limit->get<int64_t>(), kMaxPage));

            return {.body = read_page(access, rules, path, after, size, signed_in).dump()};
        }

        std::string path = text_field(params, "path");

        if (!ansekai::realtime::valid_path(path))
        {
            return error_response(400, "invalid_path");
        }

        Access rule = rules.access_of(path);

        if (method == "realtime.get")
        {
            // A hidden path looks the same as a path that isn't there
            if (rule == Access::Server)
            {
                return error_response(404, "path_not_found");
            }

            if (!signed_in && rule != Access::Public)
            {
                return no_player;
            }

            auto node = ansekai::realtime::get_node(database, access.game_id, path);

            if (!node)
            {
                return error_response(404, "path_not_found");
            }

            return {.body = json{{"node", node_json(*node, rule)}}.dump()};
        }

        if (method == "realtime.set" || method == "realtime.delete")
        {
            if (rule != Access::Shared)
            {
                return error_response(403, "read_only_path");
            }

            if (!signed_in)
            {
                return no_player;
            }

            return method == "realtime.set" ? write_value(access.game_id, rules, access.sdk_access, path, params) : remove_value(access.game_id, rules, access.sdk_access, path, params);
        }

        return error_response(404, "unknown_method");
    }

    Response http_call(const Request &request, std::string_view method)
    {
        json params = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !params.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = ansekai::players::request_access(request, "realtime");

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = ansekai::players::check_gate(*access, request.peer); stop.status != 0)
        {
            return ansekai::players::name_protocol(std::move(stop), *access);
        }

        return ansekai::players::name_protocol(ansekai::realtime::client_call(*access, method, params, ansekai::players::request_token(request), nullptr), *access);
    }

    // The panel: the owner of the game reaches every path, the rules are for clients
    struct PanelGame
    {
        std::string id;
        Rules rules;
        bool sdk_access;
    };

    std::optional<PanelGame> panel_game(const Request &request, const std::string &game_id)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user || !is_uuid(game_id))
        {
            return std::nullopt;
        }

        auto detail = ansekai::games::find_game(ansekai::db::thread_connection(), user->id, game_id);

        if (!detail)
        {
            return std::nullopt;
        }

        return PanelGame{game_id, ansekai::realtime::parse_rules(detail->realtime.settings), detail->realtime.sdk_access};
    }

    Response panel_list(const Request &request)
    {
        auto game = panel_game(request, request.query_value("id"));
        std::string prefix = request.query_value("path");

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        if (!valid_prefix(prefix))
        {
            return error_response(400, "invalid_path");
        }

        json children = json::array();

        for (const Child &child : ansekai::realtime::list_children(ansekai::db::thread_connection(), game->id, prefix))
        {
            json line = {{"name", child.name}, {"path", prefix.empty() ? child.name : prefix + "/" + child.name}, {"paths", child.paths}};

            line["node"] = child.node ? node_json(*child.node, game->rules.access_of(child.node->path)) : json(nullptr);
            children.push_back(line);
        }

        // A path can hold a value and more paths at the same time
        auto own = prefix.empty() ? std::nullopt : ansekai::realtime::get_node(ansekai::db::thread_connection(), game->id, prefix);
        json page = {{"children", children}};

        page["node"] = own ? node_json(*own, game->rules.access_of(prefix)) : json(nullptr);

        return {.body = page.dump()};
    }

    Response panel_write(const Request &request, bool remove)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));
        std::string path = text_field(body, "path");

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        if (!ansekai::realtime::valid_path(path))
        {
            return error_response(400, "invalid_path");
        }

        return remove ? remove_value(game->id, game->rules, game->sdk_access, path, body) : write_value(game->id, game->rules, game->sdk_access, path, body);
    }

    // Takes a part at a time, a big folder must not hold the row of the game for long, the panel asks again until nothing is left
    Response panel_delete_tree(const Request &request)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto game = panel_game(request, text_field(body, "gameId"));
        std::string path = text_field(body, "path");

        if (!game)
        {
            return error_response(404, "game_not_found");
        }

        if (!ansekai::realtime::valid_path(path))
        {
            return error_response(400, "invalid_path");
        }

        auto &database = ansekai::db::thread_connection();
        auto nodes = ansekai::realtime::list_nodes(database, game->id, path, "", kTreePart);

        {
            ansekai::db::Transaction transaction(database);
            HeldChanges changes;

            for (const Node &node : nodes)
            {
                remove_value(game->id, game->rules, game->sdk_access, node.path, json::object());
            }

            transaction.commit();
            changes.release();
        }

        return {.body = json{{"more", static_cast<int>(nodes.size()) == kTreePart}}.dump()};
    }

    Response change_rules(const Request &request)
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

        std::string game = text_field(body, "gameId");
        auto paths = body.find("paths");

        if (!ansekai::realtime::known_access(text_field(body, "defaultAccess")) || paths == body.end() || !paths->is_object() || paths->size() > kMaxRules)
        {
            return error_response(400, "invalid_rules");
        }

        for (const auto &[path, access] : paths->items())
        {
            if (!ansekai::realtime::valid_path(path) || !access.is_string() || !ansekai::realtime::known_access(access.get<std::string>()))
            {
                return error_response(400, "invalid_rules");
            }
        }

        json settings = {{"defaultAccess", body["defaultAccess"]}, {"paths", *paths}};

        if (!is_uuid(game) || !ansekai::games::set_module_settings(ansekai::db::thread_connection(), user->id, game, "realtime", settings.dump()))
        {
            return error_response(404, "game_not_found");
        }

        return {.body = "{}"};
    }
} // namespace

HeldChanges::HeldChanges()
{
    t_held_changes.clear();
    t_held_last.clear();
    t_held = &t_held_changes;
}

/**
 * Destructor
 */
HeldChanges::~HeldChanges()
{
    t_held = nullptr;
    t_held_changes.clear();
    t_held_last.clear();
}

/**
 * Run when the changes are safe
 */
void ansekai::realtime::after_commit(std::function<void()> tell)
{
    if (t_held != nullptr)
    {
        t_held->push_back(std::move(tell));
        return;
    }

    tell();
}

/**
 * Run when the listeners were told
 */
void ansekai::realtime::after_told(std::function<void()> last)
{
    if (t_held != nullptr)
    {
        t_held_last.push_back(std::move(last));
        return;
    }

    last();
}

/**
 * Does the thread hold its changes
 */
bool ansekai::realtime::holding()
{
    return t_held != nullptr;
}

/**
 * Tell the listeners
 */
void HeldChanges::release()
{
    t_held = nullptr;

    for (const auto &tell : t_held_changes)
    {
        tell();
    }

    t_held_changes.clear();

    for (const auto &last : t_held_last)
    {
        last();
    }

    t_held_last.clear();
}

/**
 * Run a call of a plugin
 */
Response ansekai::realtime::server_call(const GameAccess &access, std::string_view method, const json &params)
{
    Rules rules = parse_rules(access.settings);
    std::string path = text_field(params, "path");

    if (method == "realtime.list")
    {
        if (!valid_prefix(path))
        {
            return error_response(400, "invalid_path");
        }

        Rules open;

        open.default_access = Access::Shared;

        return {.body = read_page(access, open, path, "", kMaxPage, true).dump()};
    }

    if (!valid_path(path))
    {
        return error_response(400, "invalid_path");
    }

    if (method == "realtime.get")
    {
        auto node = get_node(ansekai::db::thread_connection(), access.game_id, path);

        return node ? Response{.body = json{{"node", node_json(*node, rules.access_of(path))}}.dump()} : error_response(404, "path_not_found");
    }

    return method == "realtime.set" ? write_value(access.game_id, rules, access.sdk_access, path, params) : remove_value(access.game_id, rules, access.sdk_access, path, params);
}

/**
 * Run a call of a game client
 */
Response ansekai::realtime::client_call(const GameAccess &access, std::string_view method, const json &params, std::string_view token, const std::shared_ptr<Channel> &channel)
{
    Rules rules = parse_rules(access.settings);
    Player player;
    SessionState state = token.empty() ? SessionState::Missing : ansekai::players::session_player(ansekai::db::thread_connection(), access.game_id, token, player);
    bool signed_in = state == SessionState::Active;
    Response no_player = error_response(401, state == SessionState::Expired ? "token_expired" : "not_signed_in");

    bool live = method == "realtime.subscribe" || method == "realtime.unsubscribe" || method == "realtime.ping";

    if (live && !channel)
    {
        return error_response(400, "live_connection_needed");
    }

    Response response = live ? live_call(access, rules, method, params, signed_in, *channel) : open_call(access, rules, method, params, signed_in, std::move(no_player));

    // Only values that leave are paid, a ping or an error is the cost of the connection
    if (response.status == 200 && (method == "realtime.get" || method == "realtime.list" || method == "realtime.sync" || method == "realtime.subscribe"))
    {
        ansekai::usage::meter().add_read(access.game_id, static_cast<int64_t>(response.body.size()));
    }

    return response;
}

/**
 * Add the routes of /api/realtime and /api/game/realtime
 */
void ansekai::realtime::add_routes(Router &router)
{
    auto add = [&router](const char *path, const char *method)
    {
        std::string name = method;

        ansekai::players::add_client_route(router, "POST", path, [name](const Request &request) { return http_call(request, name); });
    };

    add("/api/realtime/get", "realtime.get");
    add("/api/realtime/list", "realtime.list");
    add("/api/realtime/set", "realtime.set");
    add("/api/realtime/delete", "realtime.delete");
    add("/api/realtime/sync", "realtime.sync");

    router.add("GET", "/api/game/realtime", [](const Request &request) { return panel_list(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/realtime/set", [](const Request &request) { return panel_write(request, false); }, RouteMode::Blocking);
    router.add("POST", "/api/game/realtime/delete", [](const Request &request) { return panel_write(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/game/realtime/delete-tree", [](const Request &request) { return panel_delete_tree(request); }, RouteMode::Blocking);
    router.add("POST", "/api/game/realtime/rules", [](const Request &request) { return change_rules(request); }, RouteMode::Blocking);
}
