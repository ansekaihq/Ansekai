#include "ansekai/site/notify.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kSendSeconds = 10;
constexpr long kPollSeconds = 25; // Telegram holds a read this long while nothing comes
constexpr int kCodeMinutes = 10;
constexpr int64_t kMaxCents = 10000000;
constexpr std::size_t kCurvePoints = 5; // The start of the month, its quarters and its end

namespace
{
    // Every event with its channels on and the number it takes, what the panel shows before anything was saved
    const json kDefaults = {
        {ansekai::site::notify::kBalanceLow, {{"email", true}, {"telegram", true}, {"cents", 500}}},
        {ansekai::site::notify::kSpendFast, {{"email", true}, {"telegram", true}, {"curve", json::array()}}}, // Empty follows the month before
        {ansekai::site::notify::kTopup, {{"email", false}, {"telegram", true}}},
        {ansekai::site::notify::kRegionsStopped, {{"email", true}, {"telegram", true}}},
        {ansekai::site::notify::kGameStopped, {{"email", true}, {"telegram", true}}},
    };

    std::string api()
    {
        const char *set = std::getenv("ANSEKAI_TELEGRAM_API");

        return set != nullptr && *set != '\0' ? set : "https://api.telegram.org";
    }

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *into)
    {
        static_cast<std::string *>(into)->append(data, size * count);
        return size * count;
    }

    // A method of the bot, what it answered in result; null when it couldn't be reached or refused
    json call_bot(const std::string &token, const std::string &method, const json &body, long seconds = kSendSeconds)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string url = api() + "/bot" + token + "/" + method;
        std::string text = body.dump();
        std::string answer;
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr, "Content-Type: application/json"), curl_slist_free_all);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, text.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(text.size()));
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, seconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);

        if (curl_easy_perform(curl.get()) != CURLE_OK)
        {
            return nullptr;
        }

        json read = ansekai::core::parse_json(answer);

        return read.is_object() && read.value("ok", false) && read.contains("result") ? read["result"] : json(nullptr);
    }

    // The bot of the alerts of the admin side, empty while none is set
    std::string bot_token(Database &database)
    {
        auto rows = database.query("SELECT alerts::text FROM site_settings");
        json read = rows.empty() ? json() : ansekai::core::parse_json(ansekai::site::secrets::open_alerts(*rows.front()[0]));

        return read.is_object() ? read.value("telegramToken", "") : "";
    }

    // The name of the bot for the link of the Account page, asked once for each token
    std::mutex bot_mutex;
    std::string known_token;
    std::string known_name;

    std::string bot_name(const std::string &token)
    {
        std::scoped_lock lock(bot_mutex);

        if (token != known_token || known_name.empty())
        {
            json me = call_bot(token, "getMe", json::object());

            known_token = token;
            known_name = me.is_object() ? me.value("username", "") : "";
        }

        return known_name;
    }

    void say(const std::string &token, const std::string &chat, const std::string &text)
    {
        call_bot(token, "sendMessage", {{"chat_id", chat}, {"text", text}});
    }

    // A message to the bot: /start with a code links the chat to the account that made the code, /stop unlinks it
    void hear(Database &database, const std::string &token, const json &message)
    {
        if (!message.is_object() || !message.contains("chat") || !message["chat"].is_object() || !message.contains("text") || !message["text"].is_string())
        {
            return;
        }

        std::string chat = message["chat"].contains("id") ? message["chat"]["id"].dump() : "";
        std::string text = message["text"].get<std::string>();
        std::string username = message.contains("from") && message["from"].is_object() ? message["from"].value("username", "") : "";

        if (chat.empty())
        {
            return;
        }

        if (text.starts_with("/start "))
        {
            auto linked = database.query("WITH used AS (DELETE FROM telegram_codes WHERE code = $1 AND expires_at > now() RETURNING user_id) "
                                         "INSERT INTO user_telegram (user_id, chat_id, username) SELECT user_id, $2, $3 FROM used "
                                         "ON CONFLICT (user_id) DO UPDATE SET chat_id = EXCLUDED.chat_id, username = EXCLUDED.username, linked_at = now() RETURNING user_id",
                                         {text.substr(7), chat, username});

            say(token, chat, linked.empty() ? "That link is old or was used already. Make a new one on the Account page of Ansekai."
                                            : "Linked. Ansekai tells you here what you picked on the Balance page. Send /stop to unlink.");
            return;
        }

        if (text == "/stop")
        {
            bool gone = !database.query("DELETE FROM user_telegram WHERE chat_id = $1 RETURNING user_id", {chat}).empty();

            say(token, chat, gone ? "Unlinked, nothing more comes here." : "This chat isn't linked to an account.");
            return;
        }

        say(token, chat, "Link this chat on the Account page of Ansekai, it opens this bot with a code. Send /stop to unlink.");
    }

    json merged(const json &stored)
    {
        json settings = kDefaults;

        for (const auto &[event, defaults] : kDefaults.items())
        {
            if (!stored.is_object() || !stored.contains(event) || !stored[event].is_object())
            {
                continue;
            }

            for (const auto &[field, value] : defaults.items())
            {
                const json &given = stored[event].contains(field) ? stored[event][field] : json(nullptr);

                if ((value.is_boolean() && given.is_boolean()) || (value.is_number_integer() && given.is_number_integer()) || (value.is_array() && given.is_array()))
                {
                    settings[event][field] = given;
                }
            }
        }

        return settings;
    }

    Response telegram_state(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        auto linked = database.query("SELECT username, to_char(linked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM user_telegram WHERE user_id = $1", {user->id});

        return {.body = json{{"available", !bot_token(database).empty()},
                             {"linked", !linked.empty()},
                             {"username", linked.empty() ? "" : *linked.front()[0]},
                             {"linkedAt", linked.empty() ? json(nullptr) : json(*linked.front()[1])}}
                            .dump()};
    }

    // A code for the bot: the link opens Telegram with it, the bot links the chat that sends it
    Response telegram_link(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!ansekai::auth::is_json(request))
        {
            return error_response(400, "invalid_request");
        }

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        std::string token = bot_token(database);
        std::string name = token.empty() ? "" : bot_name(token);

        if (name.empty())
        {
            return error_response(503, "telegram_unavailable");
        }

        std::string code = ansekai::auth::random_token(18);

        database.query("DELETE FROM telegram_codes WHERE user_id = $1 OR expires_at < now()", {user->id});
        database.query("INSERT INTO telegram_codes (code, user_id, expires_at) VALUES ($1, $2, now() + $3 * interval '1 minute')", {code, user->id, std::to_string(kCodeMinutes)});

        return {.body = json{{"url", "https://t.me/" + name + "?start=" + code}}.dump()};
    }

    Response telegram_unlink(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!ansekai::auth::is_json(request))
        {
            return error_response(400, "invalid_request");
        }

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        auto &database = ansekai::db::thread_connection();
        auto gone = database.query("DELETE FROM user_telegram WHERE user_id = $1 RETURNING chat_id", {user->id});
        std::string token = bot_token(database);

        if (!gone.empty() && !token.empty())
        {
            say(token, *gone.front()[0], "Unlinked from the Account page, nothing more comes here.");
        }

        return {.body = "{}"};
    }

    Response notifications(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        return {.body = json{{"notifications", ansekai::site::notify::settings_of(ansekai::db::thread_connection(), user->id)}}.dump()};
    }

    // The settings as the panel sends them, only known events and fields of the right kind, numbers in their range
    Response save_notifications(const Request &request)
    {
        auto user = ansekai::auth::request_user(request);
        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object() || !body.contains("notifications") || !body["notifications"].is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (!user)
        {
            return error_response(401, "not_signed_in");
        }

        // An amount that isn't whole cents is refused, not left at the default
        const json &low = body["notifications"].value(ansekai::site::notify::kBalanceLow, json::object());

        if (low.is_object() && low.contains("cents") && !low["cents"].is_number_integer())
        {
            return error_response(400, "invalid_amount");
        }

        json settings = merged(body["notifications"]);
        int64_t cents = settings[ansekai::site::notify::kBalanceLow]["cents"].get<int64_t>();
        const json &curve = settings[ansekai::site::notify::kSpendFast]["curve"];

        if (cents < 0 || cents > kMaxCents)
        {
            return error_response(400, "invalid_amount");
        }

        // A curve of the month: its points in cents, none going down, or none at all
        if (!curve.empty())
        {
            bool fits = curve.size() == kCurvePoints;

            for (std::size_t index = 0; fits && index < curve.size(); index++)
            {
                fits = curve[index].is_number_integer() && curve[index].get<int64_t>() >= 0 && curve[index].get<int64_t>() <= kMaxCents &&
                       (index == 0 || curve[index].get<int64_t>() >= curve[index - 1].get<int64_t>());
            }

            if (!fits)
            {
                return error_response(400, "invalid_curve");
            }
        }

        auto &database = ansekai::db::thread_connection();

        database.query("UPDATE users SET notifications = $2::jsonb WHERE id = $1", {user->id, settings.dump()});

        return {.body = json{{"notifications", settings}}.dump()};
    }
} // namespace

/**
 * The settings of a user
 */
json ansekai::site::notify::settings_of(Database &database, const std::string &user_id)
{
    auto rows = database.query("SELECT notifications::text FROM users WHERE id = $1", {user_id});

    return merged(rows.empty() ? json::object() : ansekai::core::parse_json(*rows.front()[0]));
}

/**
 * Tell a user of an event
 */
void ansekai::site::notify::tell(Database &database, const std::string &user_id, const char *event, const std::string &title, const std::string &text, bool once)
{
    if (once && database.query("INSERT INTO notices_told (user_id, event) VALUES ($1, $2) ON CONFLICT DO NOTHING RETURNING user_id", {user_id, event}).empty())
    {
        return;
    }

    json wanted = settings_of(database, user_id)[event];

    if (wanted.value("email", false))
    {
        ansekai::mail::send_to_user(database, user_id, ansekai::mail::templates::kNotice, {{"title", title}, {"text", text}});
    }

    if (!wanted.value("telegram", false))
    {
        return;
    }

    auto chat = database.query("SELECT chat_id FROM user_telegram WHERE user_id = $1", {user_id});
    std::string token = bot_token(database);

    if (!chat.empty() && !token.empty())
    {
        say(token, *chat.front()[0], title + "\n" + text);
    }
}

/**
 * The event can be told again
 */
void ansekai::site::notify::clear(Database &database, const std::string &user_id, const char *event)
{
    database.query("DELETE FROM notices_told WHERE user_id = $1 AND event = $2", {user_id, event});
}

/**
 * Read what the bot hears
 */
void ansekai::site::notify::run_telegram(std::stop_token stop)
{
    int64_t offset = 0;

    while (!stop.stop_requested())
    {
        bool heard = false;

        try
        {
            auto settings = ansekai::site::settings();
            auto &database = ansekai::db::thread_connection();
            std::string token = settings->setup_done && settings->role == "main" && ansekai::office::papers::may_send() ? bot_token(database) : ""; // Telegram gives each message to one server alone

            if (!token.empty())
            {
                json updates = call_bot(token, "getUpdates", {{"offset", offset}, {"timeout", kPollSeconds}, {"allowed_updates", {"message"}}}, kPollSeconds + kSendSeconds);

                for (const auto &update : updates.is_array() ? updates : json::array())
                {
                    offset = std::max(offset, update.value("update_id", int64_t(0)) + 1);
                    hear(database, token, update.value("message", json(nullptr)));
                    heard = true;
                }
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "the telegram bot failed: " << error.what() << std::endl;
        }

        // A bot that answered at once with nothing, or none at all, is asked again a little later
        for (int waited = 0; !heard && waited < 10 && !stop.stop_requested(); waited++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

/**
 * Add the routes
 */
void ansekai::site::notify::add_routes(Router &router)
{
    router.add("GET", "/api/account/telegram", telegram_state, RouteMode::Blocking);
    router.add("POST", "/api/account/telegram/link", telegram_link, RouteMode::Blocking);
    router.add("POST", "/api/account/telegram/unlink", telegram_unlink, RouteMode::Blocking);
    router.add("GET", "/api/account/notifications", notifications, RouteMode::Blocking);
    router.add("POST", "/api/account/notifications", save_notifications, RouteMode::Blocking);
}
