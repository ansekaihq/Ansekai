#include "ansekai/players/routes.hpp"

#include "ansekai/auth/accounts.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/cache/routes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/data/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/games/modules.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/link/cipher.hpp"
#include "ansekai/link/kem.hpp"
#include "ansekai/players/codes.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/players/stopped.hpp"
#include "ansekai/plugins/routes.hpp"
#include "ansekai/realtime/routes.hpp"
#include "ansekai/rooms/rooms.hpp"
#include "ansekai/storage/routes.hpp"
#include "ansekai/usage/cpu.hpp"
#include "ansekai/usage/spend.hpp"
#include "ansekai/webtransport/server.hpp"
#include "ansekai/metrics/metrics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <exception>
#include <format>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <utility>

/**
 * Usings
 */
using ansekai::core::Config;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::link::SessionTable;
using ansekai::players::GameAccess;
using ansekai::players::GoogleAccount;
using ansekai::players::Player;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kBearer = "Bearer ";
constexpr std::size_t kMinPasswordSize = 8;
constexpr std::size_t kMaxPasswordSize = 128;
constexpr std::size_t kMaxGoogleTokenSize = 4096; // ID tokens of Google are about 1 KB
constexpr int kGoogleAgainSeconds = 120; // A client that lost the answer may send its Google token again this long
constexpr int kGuessWindow = 15 * 60;    // Wrong passwords of one player from one address, from everywhere, and what an address has after that
constexpr int kGuessesFromOne = 10;
constexpr int kGuessesFromAll = 50;
constexpr int kGuessesFew = 3;
constexpr ansekai::limits::Rule kGuessesOfAddress{ansekai::limits::Scope::SameIp, kGuessWindow, 50, 0}; // Wrong passwords of one address in a game, whoever they are of
constexpr ansekai::limits::Rule kEmailChecks{ansekai::limits::Scope::SameIp, 3600, 100, 0}; // Answers about an email an address gets in an hour
constexpr ansekai::limits::Rule kCodesOfLine{ansekai::limits::Scope::SameIp, 3600, 300, 0}; // Codes a whole line of IPv6 asks for

namespace
{
    std::string to_hex(std::string_view bytes)
    {
        std::string text;

        for (unsigned char byte : bytes)
        {
            text += std::format("{:02x}", byte);
        }

        return text;
    }

    // Empty means that the text is not hex
    std::optional<std::string> from_hex(std::string_view text)
    {
        if (text.size() % 2 != 0)
        {
            return std::nullopt;
        }

        std::string bytes;

        for (std::size_t index = 0; index < text.size(); index += 2)
        {
            unsigned value = 0;
            auto end = text.data() + index + 2;
            auto result = std::from_chars(text.data() + index, end, value, 16);

            if (result.ec != std::errc() || result.ptr != end)
            {
                return std::nullopt;
            }

            bytes.push_back(static_cast<char>(value));
        }

        return bytes;
    }

    // Turn a key exchange setting into the name of its algorithm
    std::string algorithm_of(std::string_view key_exchange)
    {
        return key_exchange == "ml_kem_512" ? "ML-KEM-512" : key_exchange == "ml_kem_768" ? "ML-KEM-768" : "ML-KEM-1024";
    }

    json player_json(const Player &player)
    {
        return {{"id", player.id}, {"email", player.guest ? json(nullptr) : json(player.email)}, {"guest", player.guest}, {"verified", player.verified}};
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The SDK a client says it is, like godot/1.0.1, only its name counts
    std::string sdk_of(const Request &request)
    {
        std::string_view header = request.header("X-Ansekai-SDK");
        std::string name(header.substr(0, header.find('/')));

        std::ranges::transform(name, name.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        return name;
    }

    std::optional<GameAccess> access_of(const Request &request, const std::string &module = "auth")
    {
        std::string_view key = request.header("X-Ansekai-Key");
        auto access = key.empty() ? std::nullopt : ansekai::players::find_access(ansekai::db::thread_connection(), key, module);

        if (access)
        {
            access->client_sdk = sdk_of(request);
        }

        return access;
    }

    // A connection for one plugin only opens while that plugin keeps its own settings, otherwise the module decides
    std::optional<GameAccess> own_road(std::optional<GameAccess> access, const std::string &module)
    {
        if (access && ansekai::games::plugin_key(module) && !ansekai::games::module_in_game(ansekai::db::thread_connection(), access->game_id, module))
        {
            return ansekai::players::find_access_by_id(ansekai::db::thread_connection(), access->game_id, "plugins");
        }

        return access;
    }

    // Get the token after Bearer, it is empty if the header has another form
    std::string_view bearer_token(const Request &request)
    {
        std::string_view header = request.header("Authorization");

        return header.starts_with(kBearer) ? header.substr(kBearer.size()) : std::string_view();
    }

    Response signed_in(const Player &player, int status)
    {
        auto opened = ansekai::players::create_session(ansekai::db::thread_connection(), player);

        // The account closed while this sign in was on its way, like by a new password: what was checked doesn't open it any more
        if (!opened)
        {
            return error_response(401, "invalid_credentials");
        }

        const auto &session = *opened;

        return {.status = status, .body = json{{"player", player_json(player)}, {"token", session.token}, {"expiresAt", session.expires_at ? json(*session.expires_at) : json(nullptr)}}.dump()};
    }

    // Register and upgrade tell whether an email has an account in the game, and the key of a client is no secret: one address asks only so
    // often, a list of emails isn't checked against the players of a game
    Response email_checks(const GameAccess &access, std::string_view ip)
    {
        static ansekai::limits::Limiter limiter;

        auto verdict = limiter.check(access.game_id + "|email", ansekai::limits::Policy{.rules = {kEmailChecks}, .allow = {}, .block = {}}, ip);

        if (verdict.status == 0)
        {
            return {.status = 0};
        }

        Response response = error_response(verdict.status, verdict.code);

        response.body = json{{"error", verdict.code}, {"retryAfter", verdict.retry_after}}.dump();
        response.headers.emplace_back("Retry-After", std::to_string(verdict.retry_after));

        return response;
    }

    Response register_player(const GameAccess &access, const json &body, std::string_view ip)
    {
        if (!access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));
        std::string password = text_field(body, "password");

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        if (Response stop = email_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        auto player = ansekai::players::create_player(ansekai::db::thread_connection(), access.game_id, email, password);

        if (!player)
        {
            return error_response(409, "email_taken");
        }

        ansekai::plugins::fire(access.game_id, "player.registered", player->id);

        return signed_in(*player, 201);
    }

    Response wait_for(int seconds)
    {
        return {.status = 429, .body = json{{"error", "rate_limited"}, {"retryAfter", seconds}}.dump(), .headers = {{"Retry-After", std::to_string(seconds)}}};
    }

    // Every game counts wrong passwords, with limits of its own developer or without: guessing gets slow, and a flood of guesses leaves the password hash
    // free for those who sign in. Only wrong ones count, many players behind one address sign in at once. Every place that takes a password comes here
    std::optional<Player> check_password(const GameAccess &access, const std::string &email, const std::string &password, std::string_view ip, Response &refusal)
    {
        static ansekai::limits::Guesses guesses(kGuessWindow, kGuessesFromOne, kGuessesFromAll, kGuessesFew);
        static ansekai::limits::Limiter addresses;
        static const ansekai::limits::Policy of_address{.rules = {kGuessesOfAddress}, .allow = {}, .block = {}};

        refusal = error_response(401, "invalid_credentials");

        // A long password would only make the hash slower
        if (password.size() > kMaxPasswordSize)
        {
            return std::nullopt;
        }

        std::string account = access.game_id + "|" + email;

        if (auto verdict = addresses.check(access.game_id, of_address, ip); verdict.status != 0)
        {
            refusal = wait_for(verdict.retry_after);
            return std::nullopt;
        }

        auto taken = guesses.take(account, ip);

        if (taken.wait > 0)
        {
            refusal = wait_for(taken.wait);
            return std::nullopt;
        }

        auto player = ansekai::players::verify_player(ansekai::db::thread_connection(), access.game_id, email, password);

        if (player)
        {
            guesses.give_back(account, ip, taken);
            addresses.give_back(access.game_id, of_address, ip);
        }

        return player;
    }

    Response login(const GameAccess &access, const json &body, std::string_view ip)
    {
        if (!access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        Response refusal;
        auto player = check_password(access, ansekai::auth::normalize_email(text_field(body, "email")), text_field(body, "password"), ip, refusal);

        if (!player)
        {
            return refusal;
        }

        ansekai::plugins::fire(access.game_id, "player.signed_in", player->id);

        return signed_in(*player, 200);
    }

    std::string locale_of(const json &body)
    {
        return text_field(body, "locale").starts_with("tr") ? "tr" : "en";
    }

    // The player of a token, or the answer for one that is none
    std::optional<Player> player_of(const GameAccess &access, std::string_view token, Response &refusal)
    {
        Player player;

        switch (ansekai::players::session_player(ansekai::db::thread_connection(), access.game_id, token, player))
        {
        case ansekai::players::SessionState::Missing:
            refusal = error_response(401, "not_signed_in");
            return std::nullopt;
        case ansekai::players::SessionState::Expired:
            refusal = error_response(401, "token_expired");
            return std::nullopt;
        case ansekai::players::SessionState::Active:
            break;
        }

        return player;
    }

    // How often one address asks for codes, with the other questions about an email. A line of IPv6 has thousands of addresses, it counts as one too
    Response code_checks(const GameAccess &access, std::string_view ip)
    {
        static ansekai::limits::Limiter lines;

        if (Response stop = email_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        auto verdict = lines.check(access.game_id + "|codes", ansekai::limits::Policy{.rules = {kCodesOfLine}, .allow = {}, .block = {}}, ansekai::limits::line_of(ip));

        return verdict.status == 0 ? Response{.status = 0} : wait_for(verdict.retry_after);
    }

    // A player forgot the password. Whether the address has a player shows nowhere: what every address hears the same comes first, and then a ticket for all
    Response forgot(const GameAccess &access, const json &body, std::string_view ip)
    {
        if (!access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (Response stop = code_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        auto &database = ansekai::db::thread_connection();
        std::string ticket = ansekai::players::codes::ask(database, {.purpose = ansekai::players::codes::kReset, .game_id = access.game_id,
                                                                     .player = ansekai::players::player_by_email(database, access.game_id, email), .address = email, .locale = locale_of(body)});

        return ticket.empty() ? error_response(503, "mail_off") : Response{.body = json{{"ticket", ticket}}.dump()};
    }

    Response wrong_code(ansekai::players::codes::Answer answer)
    {
        return answer == ansekai::players::codes::Answer::Taken   ? error_response(409, "email_taken")
               : answer == ansekai::players::codes::Answer::Wrong ? error_response(400, "wrong_code")
                                                                  : error_response(400, "code_expired");
    }

    // A ticket and a code are texts of this server, longer ones aren't looked at
    bool code_fields(const json &body, std::string &ticket, std::string &code)
    {
        ticket = text_field(body, "ticket");
        code = text_field(body, "code");

        return !ticket.empty() && ticket.size() <= 128 && !code.empty() && code.size() <= 64;
    }

    Response reset(const GameAccess &access, const json &body)
    {
        if (!access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        std::string ticket;
        std::string code;
        std::string password = text_field(body, "password");

        // Before the code, a password that is too short costs no try
        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        if (!code_fields(body, ticket, code))
        {
            return error_response(400, "code_expired");
        }

        auto done = ansekai::players::codes::reset(ansekai::db::thread_connection(), access.game_id, ticket, code, password);

        if (done.verified)
        {
            ansekai::plugins::fire(access.game_id, "player.verified", done.player_id);
        }

        // It opens no session: whoever has the new password signs in with it
        return done.answer == ansekai::players::codes::Answer::Done ? Response{.body = "{}"} : wrong_code(done.answer);
    }

    // The signed in player proves the address of the account
    Response verify(const GameAccess &access, const json &body, std::string_view token, std::string_view ip)
    {
        Response refusal;
        auto player = player_of(access, token, refusal);

        if (!player)
        {
            return refusal;
        }

        if (player->guest)
        {
            return error_response(409, "no_email");
        }

        // Once more for a game that writes from an address of ours, when the code of before came over the mail account of its developer
        if (player->verified && !ansekai::players::codes::again(ansekai::db::thread_connection(), *player))
        {
            return error_response(409, "already_verified");
        }

        if (!ansekai::game_mail::strict_address(player->email))
        {
            return error_response(400, "invalid_email");
        }

        if (Response stop = code_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        std::string ticket = ansekai::players::codes::ask(ansekai::db::thread_connection(), {.purpose = ansekai::players::codes::kVerify, .game_id = access.game_id, .player = player,
                                                                                             .address = player->email, .locale = locale_of(body)});

        return ticket.empty() ? error_response(503, "mail_off") : Response{.body = json{{"ticket", ticket}}.dump()};
    }

    // Move the account to another address. A session alone isn't enough, it may be a lost phone: the password is asked for, and the mailbox the account has now
    // agrees with a code of its own when the player proved that one
    Response change_email(const GameAccess &access, const json &body, std::string_view token, std::string_view ip)
    {
        Response refusal;
        auto player = player_of(access, token, refusal);

        if (!player)
        {
            return refusal;
        }

        if (player->guest)
        {
            return error_response(409, "no_email");
        }

        auto &database = ansekai::db::thread_connection();
        bool has_password = ansekai::players::has_password(database, player->id);

        // Nothing would show that this is the player: it proves the address first
        if (!has_password && !player->verified)
        {
            return error_response(409, "verify_first");
        }

        // Before anything about the new address is said, with the guesses of the login: this is no second place to try passwords
        if (has_password)
        {
            auto checked = check_password(access, player->email, text_field(body, "password"), ip, refusal);

            if (!checked || checked->id != player->id)
            {
                return checked ? error_response(401, "invalid_credentials") : refusal;
            }
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));

        if (!ansekai::game_mail::strict_address(email) || email == player->email)
        {
            return error_response(400, "invalid_email");
        }

        if (Response stop = code_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        if (ansekai::players::player_by_email(database, access.game_id, email))
        {
            return error_response(409, "email_taken");
        }

        std::string ticket = ansekai::players::codes::ask(database, {.purpose = ansekai::players::codes::kChange, .game_id = access.game_id, .player = player, .address = email,
                                                                     .locale = locale_of(body)});

        // The game shows a second field when the address it leaves has to agree
        return ticket.empty() ? error_response(503, "mail_off") : Response{.body = json{{"ticket", ticket}, {"currentCode", player->verified}}.dump()};
    }

    Response confirm(const GameAccess &access, const json &body, std::string_view token)
    {
        Response refusal;
        auto player = player_of(access, token, refusal);
        std::string ticket;
        std::string code;

        if (!player)
        {
            return refusal;
        }

        if (!code_fields(body, ticket, code))
        {
            return error_response(400, "code_expired");
        }

        auto done = ansekai::players::codes::confirm(ansekai::db::thread_connection(), *player, token, ticket, code, text_field(body, "currentCode").substr(0, 64));

        if (done.answer != ansekai::players::codes::Answer::Done)
        {
            return wrong_code(done.answer);
        }

        if (done.verified)
        {
            ansekai::plugins::fire(access.game_id, "player.verified", player->id);
        }

        return {.body = json{{"player", player_json(done.player)}}.dump()};
    }

    // The Google account of an ID token in the body, empty means that the token is wrong, old or for another game
    std::optional<GoogleAccount> google_account(const GameAccess &access, const json &body)
    {
        std::string token = text_field(body, "idToken");

        if (token.empty() || token.size() > kMaxGoogleTokenSize)
        {
            return std::nullopt;
        }

        auto account = ansekai::players::verify_google_token(token, access.google_clients);

        if (!account)
        {
            return std::nullopt;
        }

        account->email = ansekai::auth::normalize_email(account->email);

        // A token signs in once: Google gives a new one at every sign in, and one that leaked from a log or a device stays good for an hour
        auto &database = ansekai::db::thread_connection();

        database.query("DELETE FROM google_tokens_used WHERE expires_at < now()");

        auto used = database.query("INSERT INTO google_tokens_used AS t (token_hash, expires_at) VALUES ($1, to_timestamp($2)) ON CONFLICT (token_hash) DO UPDATE SET expires_at = t.expires_at "
                                   "RETURNING t.used_at > now() - $3 * interval '1 second'",
                                   {ansekai::auth::sha256_hex(access.game_id + ":" + token), std::to_string(account->expires), std::to_string(kGoogleAgainSeconds)});

        return *used.front()[0] == "t" ? account : std::nullopt;
    }

    // The client signs in to Google with the SDK of its platform and sends the ID token it got
    Response google(const GameAccess &access, const json &body)
    {
        if (!access.google)
        {
            return error_response(403, "method_disabled");
        }

        auto account = google_account(access, body);

        if (!account)
        {
            return error_response(401, "invalid_google_token");
        }

        bool created = false;
        auto player = ansekai::players::google_player(ansekai::db::thread_connection(), access.game_id, *account, created);

        if (!player)
        {
            return error_response(409, "email_taken");
        }

        ansekai::plugins::fire(access.game_id, created ? "player.registered" : "player.signed_in", player->id);

        return signed_in(*player, created ? 201 : 200);
    }

    // A player without an account, the client keeps the token and comes back with it
    Response guest(const GameAccess &access, const json &)
    {
        if (!access.guest)
        {
            return error_response(403, "method_disabled");
        }

        Player player = ansekai::players::create_guest(ansekai::db::thread_connection(), access.game_id);

        ansekai::plugins::fire(access.game_id, "player.registered", player.id);

        return signed_in(player, 201);
    }

    // A guest adds an email and a password, or a Google account, and keeps its id, its saves and its files
    Response upgrade(const GameAccess &access, const json &body, std::string_view token, std::string_view ip)
    {
        bool with_google = body.contains("idToken");

        if (with_google ? !access.google : !access.email_password)
        {
            return error_response(403, "method_disabled");
        }

        Player player;

        switch (ansekai::players::session_player(ansekai::db::thread_connection(), access.game_id, token, player))
        {
        case ansekai::players::SessionState::Missing:
            return error_response(401, "not_signed_in");
        case ansekai::players::SessionState::Expired:
            return error_response(401, "token_expired");
        case ansekai::players::SessionState::Active:
            break;
        }

        if (with_google)
        {
            auto account = google_account(access, body);

            if (!account)
            {
                return error_response(401, "invalid_google_token");
            }

            switch (ansekai::players::upgrade_guest_google(ansekai::db::thread_connection(), access.game_id, player.id, *account, player))
            {
            case ansekai::players::Upgrade::EmailTaken:
                return error_response(409, "google_taken");
            case ansekai::players::Upgrade::NotGuest:
                return error_response(409, "not_a_guest");
            case ansekai::players::Upgrade::Done:
                break;
            }

            return {.body = json{{"player", player_json(player)}}.dump()};
        }

        std::string email = ansekai::auth::normalize_email(text_field(body, "email"));
        std::string password = text_field(body, "password");

        if (email.empty())
        {
            return error_response(400, "invalid_email");
        }

        if (password.size() < kMinPasswordSize || password.size() > kMaxPasswordSize)
        {
            return error_response(400, "invalid_password");
        }

        if (Response stop = email_checks(access, ip); stop.status != 0)
        {
            return stop;
        }

        switch (ansekai::players::upgrade_guest(ansekai::db::thread_connection(), access.game_id, player.id, email, password, player))
        {
        case ansekai::players::Upgrade::EmailTaken:
            return error_response(409, "email_taken");
        case ansekai::players::Upgrade::NotGuest:
            return error_response(409, "not_a_guest");
        case ansekai::players::Upgrade::Done:
            break;
        }

        // The session that it has goes on, nothing to sign in again
        return {.body = json{{"player", player_json(player)}}.dump()};
    }

    Response me(const GameAccess &access, std::string_view token)
    {
        Response refusal;
        auto player = player_of(access, token, refusal);

        return player ? Response{.body = json{{"player", player_json(*player)}}.dump()} : refusal;
    }

    Response logout(const GameAccess &access, std::string_view token)
    {
        ansekai::players::delete_session(ansekai::db::thread_connection(), access.game_id, token);

        return {.body = "{}"};
    }

    // Browser games run on other addresses, and a game key is public so any page can use these routes
    Response with_cors(Response response)
    {
        response.headers.emplace_back("Access-Control-Allow-Origin", "*");
        response.headers.emplace_back("Access-Control-Expose-Headers", "Retry-After, X-Ansekai-Protocol, X-Ansekai-Browser, X-Ansekai-Lane, X-Ansekai-Files, ETag, Content-Range, Content-Disposition, Accept-Ranges");

        return response;
    }

    Response preflight(const Request &)
    {
        return with_cors({.status = 204,
                          .headers = {{"Access-Control-Allow-Methods", "GET, POST, OPTIONS"},
                                      {"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Ansekai-Key, X-Ansekai-SDK, X-Ansekai-Ticket, Range, If-None-Match"},
                                      {"Access-Control-Max-Age", "86400"}}});
    }

    // A browser can't open TCP or UDP, a module on them names what it takes instead
    bool over_link(const GameAccess &access)
    {
        return access.mode == "tcp" || access.mode == "udp";
    }

    std::string browser_list(const GameAccess &access)
    {
        std::string list;

        for (const std::string &mode : access.browser_modes)
        {
            list += (list.empty() ? "" : ",") + mode;
        }

        return list;
    }


    // Every connection reaches every module, a client on another one hears where the module wants it
        Response with_protocol(Response response, const GameAccess &access)
    {
        if (access.mode != "http")
        {
            response.headers.emplace_back("X-Ansekai-Protocol", access.mode);
        }

        if (over_link(access))
        {
            response.headers.emplace_back("X-Ansekai-Browser", browser_list(access));
        }

        return response;
    }

    // Asked before anything costly, a flood must not reach the password hash
    // The Web SDK starts every client on HTTP, so a game that ships it can't close HTTP, and browsers keep what they take for TCP or UDP
    bool wrong_connection(const GameAccess &access, std::string_view transport)
    {
        return access.exclusive && !transport.empty() && transport != access.mode && !(transport == "http" && access.web_sdk) &&
               !(over_link(access) && std::ranges::contains(access.browser_modes, transport));
    }

    Response refused(const GameAccess &access, std::string_view ip, std::string_view transport)
    {
        static ansekai::limits::Limiter limiter;

        // Deleted, or its account is held by the admin
        if (access.stopped)
        {
            return error_response(403, "game_stopped");
        }

        if (!access.sdk_access)
        {
            return error_response(403, "sdk_disabled");
        }

        // The plugin of an engine that the owner turned off on the SDK page; a name tells, it proves nothing, the key still lets in
        if (ansekai::games::engine_sdk(access.client_sdk) && !std::ranges::contains(access.sdks, access.client_sdk))
        {
            Response response = error_response(403, "sdk_off");

            response.body = json{{"error", "sdk_off"}, {"sdk", access.client_sdk}}.dump();

            return response;
        }

        // Over its overage limit a game keeps signing players in and keeping their saves, the plan pays for those; what costs waits
        if (access.module != "auth" && access.module != "data" && ansekai::usage::over_limit(access.game_id))
        {
            return error_response(403, "overage_limit");
        }

        // Says where the module is, so a client can move there instead of giving up
        if (wrong_connection(access, transport))
        {
            Response response = error_response(403, "wrong_connection");

            json body = {{"error", "wrong_connection"}, {"protocol", access.mode}};

            if (over_link(access))
            {
                body["browser"] = access.browser_modes;
            }

            response.body = body.dump();

            return response;
        }

        auto policy = ansekai::limits::parse_policy(json::parse(access.limits));
        auto verdict = limiter.check(access.game_id + "|" + access.module, policy.value_or(ansekai::limits::Policy{}), ip);

        ansekai::metrics::game_call(access.game_id, verdict.status != 0);

        if (verdict.status == 0)
        {
            return {.status = 0};
        }

        Response response = error_response(verdict.status, verdict.code);

        if (verdict.retry_after > 0)
        {
            response.body = json{{"error", verdict.code}, {"retryAfter", verdict.retry_after}}.dump();
            response.headers.emplace_back("Retry-After", std::to_string(verdict.retry_after));
        }

        return response;
    }

    // Every transport ends here, so all of them follow the same rules
    Response http_call(const Request &request, const std::function<Response(const GameAccess &, const json &)> &run)
    {
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = refused(*access, request.peer, "http"); stop.status != 0)
        {
            return with_protocol(std::move(stop), *access);
        }

        Response response = run(*access, body);

        if (response.status >= 500)
        {
            ansekai::metrics::game_error(access->game_id);
        }

        return with_protocol(std::move(response), *access);
    }

    Response http_token_call(const Request &request, const std::function<Response(const GameAccess &, std::string_view)> &run)
    {
        auto access = access_of(request);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = refused(*access, request.peer, "http"); stop.status != 0)
        {
            return with_protocol(std::move(stop), *access);
        }

        return with_protocol(run(*access, bearer_token(request)), *access);
    }

    // Keys of the TCP and UDP ports travel inside TLS, nothing else on this server hands out secrets
    Response open_link(const Config &config, SessionTable &sessions, const Request &request)
    {
        json wanted = ansekai::core::parse_json(request.body);
        std::string module = wanted.is_object() && wanted.contains("module") ? text_field(wanted, "module") : "auth";

        if ((!ansekai::games::known_module(module) && !ansekai::games::plugin_key(module)) || ansekai::games::http_only(module))
        {
            return error_response(400, "invalid_module");
        }

        auto access = own_road(access_of(request, module), module);

        if (!access)
        {
            return error_response(401, "invalid_key");
        }

        if (Response stop = refused(*access, request.peer, ""); stop.status != 0)
        {
            return stop;
        }

        return ansekai::players::link_session(config, sessions, request, *access, access->game_id);
    }
} // namespace

/**
 * Hand out a key for TCP or UDP, the session belongs to the game or to a room of it
 */
Response ansekai::players::link_session(const Config &config, SessionTable &sessions, const Request &request, const GameAccess &access, const std::string &session_game)
{
    if (!request.secure && !config.insecure_link)
    {
        return error_response(403, "tls_required");
    }

    std::optional<ansekai::link::Encapsulation> encapsulation;

    if (access.key_exchange != "tls")
    {
        json body = ansekai::core::parse_json(request.body);
        auto public_key = body.is_object() ? from_hex(text_field(body, "publicKey")) : std::nullopt;

        if (public_key)
        {
            encapsulation = ansekai::link::encapsulate(algorithm_of(access.key_exchange), *public_key);
        }

        // The answer names the key exchange, a client learns which public key to send without trying them all
        if (!encapsulation)
        {
            return {.status = 400, .body = json{{"error", "invalid_public_key"}, {"keyExchange", access.key_exchange}}.dump()};
        }
    }

    auto session = sessions.create(session_game, ansekai::link::cipher_from(access.encryption), access.delivery == "reliable", request.peer, access.game_id);

    if (!session)
    {
        return ansekai::http::busy_response();
    }

    session->once = session_game != access.game_id;

    // The address that asked over TLS is the client's, its packets get everything from the first one; nothing reads the session before its id leaves with the answer
    session->proven_ips.push_back(request.peer.starts_with("::ffff:") ? request.peer.substr(7) : request.peer);

    json answer = {{"sessionId", to_hex(session->id)},
                   {"key", to_hex(session->key)},
                   {"encryption", access.encryption},
                   {"keyExchange", access.key_exchange},
                   {"mode", access.mode},
                   {"tcpPort", config.tcp_port},
                   {"udpPort", config.udp_port}};

    if (encapsulation)
    {
        answer["ciphertext"] = to_hex(encapsulation->ciphertext);

        // Nothing can use the session yet, its id only leaves with this answer
        session->key = ansekai::link::derive_key(encapsulation->secret, session->key);
    }

    return {.status = 201, .body = answer.dump()};
}

/**
 * Add a route for game clients
 */
void ansekai::players::add_client_route(Router &router, const char *method, const char *path, ansekai::http::Handler handler)
{
    // The game is learned from the key of the request, the time until then counts for it too
    router.add(method, path, [handler = std::move(handler)](const Request &request)
    {
        ansekai::usage::cpu::Scope cpu;

        return with_cors(handler(request));
    }, RouteMode::Blocking);
    router.add("OPTIONS", path, preflight);
}

/**
 * Add the headers that let browser games on other addresses read a response
 */
Response ansekai::players::client_cors(Response response)
{
    return with_cors(std::move(response));
}

/**
 * Answer the preflight of a route for game clients
 */
void ansekai::players::add_client_preflight(Router &router, const char *path)
{
    router.add("OPTIONS", path, preflight);
}

/**
 * Get what the key of a request says about a module of its game
 */
std::optional<GameAccess> ansekai::players::request_access(const Request &request, const std::string &module)
{
    return access_of(request, module);
}

/**
 * Get the token of a request
 */
std::string_view ansekai::players::request_token(const Request &request)
{
    return bearer_token(request);
}

/**
 * Ask if a client can reach a module
 */
Response ansekai::players::check_gate(const GameAccess &access, std::string_view ip, std::string_view transport)
{
    return refused(access, ip, transport);
}

/**
 * Tell a client on another connection where the module wants it
 */
Response ansekai::players::name_protocol(Response response, const GameAccess &access)
{
    return with_protocol(std::move(response), access);
}

/**
 * Add the routes of /api/players and /api/link
 */
void ansekai::players::add_routes(Router &router, const Config &config, SessionTable &sessions)
{
    ansekai::players::watch_sessions(sessions);
    ansekai::players::set_google_keys_url(config.google_keys_url);

    auto add = [&router](const char *method, const char *path, ansekai::http::Handler handler)
    {
        ansekai::players::add_client_route(router, method, path, std::move(handler));
    };

    add("POST", "/api/players/register", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return register_player(access, body, request.peer); });
    });
    add("POST", "/api/players/login", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return login(access, body, request.peer); });
    });
    add("POST", "/api/players/guest", [](const Request &request) { return http_call(request, guest); });
    add("POST", "/api/players/google", [](const Request &request) { return http_call(request, google); });
    add("POST", "/api/players/upgrade", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return upgrade(access, body, bearer_token(request), request.peer); });
    });
    add("POST", "/api/players/logout", [](const Request &request) { return http_token_call(request, logout); });
    add("GET", "/api/players/me", [](const Request &request) { return http_token_call(request, me); });
    add("POST", "/api/players/forgot", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return forgot(access, body, request.peer); });
    });
    add("POST", "/api/players/reset", [](const Request &request) { return http_call(request, reset); });
    add("POST", "/api/players/verify", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return verify(access, body, bearer_token(request), request.peer); });
    });
    add("POST", "/api/players/email", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return change_email(access, body, bearer_token(request), request.peer); });
    });
    add("POST", "/api/players/confirm", [](const Request &request)
    {
        return http_call(request, [&request](const GameAccess &access, const json &body) { return confirm(access, body, bearer_token(request)); });
    });
    add("POST", "/api/link/session", [&config, &sessions](const Request &request) { return open_link(config, sessions, request); });

    // Where a browser reaches the modules over WebTransport, null when this server has none
    router.add("GET", "/api/link/webtransport", [](const Request &) { return Response{.body = json{{"webtransport", ansekai::webtransport::info()}}.dump()}; });
}

/**
 * Answer a message that came from the link server
 */
std::string ansekai::players::link_call(const std::string &game_id, std::string_view transport, std::string_view ip,
                                        const std::shared_ptr<ansekai::realtime::Channel> &channel, std::string_view message)
{
    ansekai::usage::cpu::Scope cpu(game_id);
    std::string protocol;
    std::vector<std::string> browser;
    std::string lane;
    std::string files; // Where the bytes of files go, said with every call of storage

    auto reply = [&protocol, &browser, &lane, &files](const Response &response)
    {
        json answer = {{"status", response.status}, {"body", json::parse(response.body)}};

        // Only said when the client is on the wrong road, so the usual packet stays small
        if (!protocol.empty())
        {
            answer["protocol"] = protocol;
        }

        if (!browser.empty())
        {
            answer["browser"] = browser;
        }

        if (!lane.empty())
        {
            answer["lane"] = lane;
        }

        if (!files.empty())
        {
            answer["files"] = files;
        }

        return answer.dump();
    };

    // A game that stopped while this connection was open answers nothing more
    if (ansekai::players::clients_stopped(game_id))
    {
        return reply(error_response(403, "game_stopped"));
    }

    try
    {
        json body = ansekai::core::parse_json(message);

        if (!body.is_object())
        {
            return reply(error_response(400, "invalid_request"));
        }

        std::string method = text_field(body, "method");
        std::string module = method.substr(0, method.find('.'));
        bool data_call = module == "data";
        bool realtime_call = module == "realtime";
        bool plugin_call = module == "plugins";
        bool storage_call = module == "storage";
        bool cache_call = module == "cache";
        bool rooms_call = module == "rooms"; // Rooms run code, the key of plugins lets a client reach them
        auto access = ansekai::players::find_access_by_id(ansekai::db::thread_connection(), game_id,
                                                          rooms_call ? "plugins" : data_call || realtime_call || plugin_call || storage_call || cache_call ? module : "auth");

        if (!access)
        {
            return reply(error_response(401, "invalid_key"));
        }

        // A plugin with its own settings is let in by them, and its client keeps it on its own road
        if (plugin_call)
        {
            auto params = body.find("params");

            access = ansekai::plugins::call_access(*access, params != body.end() && params->is_object() ? *params : json::object());
            lane = ansekai::plugins::lane_of(*access);
        }

        // A browser on what it takes for TCP or UDP is on the right road already, it still hears the wish for a client that can do better
        if (access->mode != transport)
        {
            protocol = access->mode;

            if (over_link(*access))
            {
                browser = access->browser_modes;
            }
        }

        if (Response stop = refused(*access, ip, transport); stop.status != 0)
        {
            // A client that lost its access must not keep hearing, the ping brings it here
            if (realtime_call && stop.status == 403 && channel)
            {
                channel->clear();
            }

            return reply(stop);
        }

        std::string token = text_field(body, "token");
        auto params = body.find("params");
        json values = params != body.end() && params->is_object() ? *params : json::object();

        if (data_call)
        {
            return reply(ansekai::data::client_call(*access, method, values, token));
        }

        if (realtime_call)
        {
            return reply(ansekai::realtime::client_call(*access, method, values, token, channel));
        }

        if (plugin_call)
        {
            return reply(ansekai::plugins::client_call(*access, method, values, token));
        }

        if (storage_call)
        {
            files = ansekai::storage::file_road(*access);
            return reply(ansekai::storage::client_call(*access, method, values, token));
        }

        if (cache_call)
        {
            return reply(ansekai::cache::client_call(*access, method, values, token));
        }

        if (rooms_call)
        {
            return reply(ansekai::rooms::client_call(*access, method, values, token));
        }

        if (method == "auth.register")
        {
            return reply(register_player(*access, values, ip));
        }

        if (method == "auth.login")
        {
            return reply(login(*access, values, ip));
        }

        if (method == "auth.guest")
        {
            return reply(guest(*access, values));
        }

        if (method == "auth.google")
        {
            return reply(google(*access, values));
        }

        if (method == "auth.upgrade")
        {
            return reply(upgrade(*access, values, token, ip));
        }

        if (method == "auth.me")
        {
            return reply(me(*access, token));
        }

        if (method == "auth.forgot")
        {
            return reply(forgot(*access, values, ip));
        }

        if (method == "auth.reset")
        {
            return reply(reset(*access, values));
        }

        if (method == "auth.verify")
        {
            return reply(verify(*access, values, token, ip));
        }

        if (method == "auth.email")
        {
            return reply(change_email(*access, values, token, ip));
        }

        if (method == "auth.confirm")
        {
            return reply(confirm(*access, values, token));
        }

        if (method == "auth.logout")
        {
            return reply(logout(*access, token));
        }

        return reply(error_response(404, "unknown_method"));
    }
    catch (const std::exception &error)
    {
        std::cerr << "link call failed: " << error.what() << std::endl;

        return reply(error_response(500, "server_error"));
    }
}

/**
 * Answer an upgrade to a WebSocket
 */
Response ansekai::players::socket_accept(const Request &request, std::string &game_id)
{
    ansekai::usage::cpu::Scope cpu;

    // A browser can't add headers to a WebSocket, the key comes in the address
    std::string module = request.query_value("module");
    std::string key = request.query_value("key");

    if (module.empty())
    {
        module = "realtime";
    }

    if ((!ansekai::games::known_module(module) && !ansekai::games::plugin_key(module)) || ansekai::games::http_only(module))
    {
        return error_response(400, "invalid_module");
    }

    auto access = own_road(ansekai::players::find_access(ansekai::db::thread_connection(), key, module), module);

    if (!access)
    {
        return error_response(401, "invalid_key");
    }

    access->client_sdk = sdk_of(request);

    if (Response stop = refused(*access, request.peer, ""); stop.status != 0)
    {
        return stop;
    }

    game_id = access->game_id;

    return {.status = 0};
}

/**
 * Answer a message that came from a WebSocket
 */
std::string ansekai::players::socket_message(const std::string &game_id, std::string_view ip, const std::shared_ptr<ansekai::realtime::Channel> &channel, std::string_view message,
                                            std::string_view transport)
{
    json body = ansekai::core::parse_json(message);
    json id = body.is_object() ? body.value("id", json(nullptr)) : json(nullptr);

    return R"({"id":)" + id.dump() + R"(,"reply":)" + ansekai::players::link_call(game_id, transport, ip, channel, message) + "}";
}
