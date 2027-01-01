#include "ansekai/site/critical.hpp"

#include "ansekai/auth/codes.hpp"
#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/auth/second_factor.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/peers.hpp"
#include "ansekai/office/round.hpp"
#include "ansekai/site/site.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <format>
#include <iostream>
#include <map>
#include <regex>
#include <stdexcept>
#include <tuple>
#include <utility>

/**
 * Usings
 */
using ansekai::auth::plan_label;
using ansekai::auth::User;
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Guarded;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using ansekai::site::Settings;
using ansekai::site::critical::in_quotes;
using ansekai::site::critical::Words;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kSessionCookie = "ansekai_session";
constexpr std::string_view kConfirmHeader = "X-Ansekai-Confirm"; // The ticket, a dot and the code of its mail
constexpr std::string_view kAdminRoutes = "/api/admin/";
constexpr std::string_view kDisable = "/api/admin/second-factor/disable";
constexpr std::string_view kUnlock = "/api/admin/unlock";
constexpr std::size_t kTicketBytes = 32;
constexpr int kLifeMinutes = 10;  // Of a ticket and its code
constexpr int kTries = 5;         // Wrong codes a ticket takes
constexpr int kMails = 5;         // Codes an admin gets by mail while one of them lives
constexpr int kMostLetters = 200; // Of a text of the request in the words
constexpr int kMostNames = 5;     // Of servers in one line, the rest is a number

namespace
{
    // What the words of a request are made from
    struct Asked
    {
        Database &database;
        const json &body;
        const Settings &settings;
        const User &admin;
        bool tr;

        std::string say(std::string english, std::string turkish) const
        {
            return tr ? std::move(turkish) : std::move(english);
        }
    };

    enum class Kind
    {
        Plain,    // The open admin side is enough
        Critical, // Asks for everything again
        Sometimes // Critical when the body changes something that is
    };

    struct Action
    {
        std::string_view path;
        Kind kind = Kind::Plain;
        Words (*words)(const Asked &asked) = nullptr; // Without them describe() has to give them
        bool (*asks)(const json &body, const Settings &settings) = nullptr;
    };

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<bool> flag_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_boolean() ? std::optional(field->get<bool>()) : std::nullopt;
    }

    std::optional<int64_t> number_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    std::string trimmed(std::string text)
    {
        auto blank = [](unsigned char letter) { return std::isspace(letter) != 0; };

        text.erase(std::ranges::find_if_not(text.rbegin(), text.rend(), blank).base(), text.end());
        text.erase(text.begin(), std::ranges::find_if_not(text, blank));

        return text;
    }

    // A sign that ends the line, that nobody sees or that turns the text around it: with one the words would read like something else.
    // U+0000 to U+001F, U+007F to U+009F, U+200B to U+200F, U+2028 to U+202E, U+2060 to U+206F and U+FEFF
    bool unseen(std::string_view letter)
    {
        auto from_to = [&letter](std::string_view first, std::string_view last) { return letter.size() == first.size() && letter >= first && letter <= last; };

        return (letter.size() == 1 && (static_cast<unsigned char>(letter[0]) < 0x20 || letter[0] == 0x7f)) || from_to("\xc2\x80", "\xc2\x9f") || from_to("\xe2\x80\x8b", "\xe2\x80\x8f") ||
               from_to("\xe2\x80\xa8", "\xe2\x80\xae") || from_to("\xe2\x81\xa0", "\xe2\x81\xaf") || letter == "\xef\xbb\xbf";
    }

    std::unexpected<Response> refused(int status, std::string_view code)
    {
        return std::unexpected(error_response(status, code));
    }

    // 1 month, 3 months
    std::string counted(int64_t count, const char *one, const char *many)
    {
        return std::format("{} {}", count, count == 1 ? one : many);
    }

    std::string time_text(int64_t milliseconds)
    {
        constexpr int64_t kLastYear = 253402300799000; // The end of 9999, a bigger number is no time anybody means

        return std::format("{:%Y-%m-%d %H:%M}", std::chrono::sys_time<std::chrono::milliseconds>(std::chrono::milliseconds(std::clamp<int64_t>(milliseconds, 0, kLastYear))));
    }

    // The time a browser sends, 2027-02-01T09:00:00.000Z, like the other times of the words. Anything else stays the way it was typed
    std::string moment_text(const std::string &typed)
    {
        static const std::regex sent(R"(^(\d{4}-\d\d-\d\d)T(\d\d:\d\d)(?::\d\d(?:\.\d{1,9})?)?Z$)");
        std::smatch found;

        return typed.size() <= 40 && std::regex_match(typed, found, sent) ? found[1].str() + " " + found[2].str() + " UTC" : in_quotes(typed);
    }

    int64_t now_milliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The name an account is known by: its email, or the username of an admin without one
    std::optional<std::string> account_of(Database &database, const std::string &id)
    {
        auto rows = database.query("SELECT COALESCE(NULLIF(email, ''), username), display_name FROM users WHERE id = $1", {ansekai::db::id(id)});

        if (rows.empty())
        {
            return std::nullopt;
        }

        return rows.front()[0] ? *rows.front()[0] : in_quotes(*rows.front()[1]);
    }

    bool is_member(Database &database, const std::string &name)
    {
        return !name.empty() && !database.query("SELECT 1 FROM network_members WHERE name = $1", {name}).empty();
    }

    /**
     * The words of the network
     */
    Words remove_server(const Asked &asked)
    {
        std::string name = text_field(asked.body, "name");

        if (name.empty() || name == asked.settings.node_name)
        {
            return refused(400, "invalid_name");
        }

        if (!is_member(asked.database, name))
        {
            return refused(404, "member_not_found");
        }

        bool forget = flag_field(asked.body, "forget").value_or(false);
        auto games = std::stoll(*asked.database.query("SELECT count(*) FROM games WHERE home = $1 AND deleted_at IS NULL", {name}).front()[0]);

        if (forget && games > 0)
        {
            return std::unexpected(Response{.status = 409, .body = json{{"error", "member_has_games"}, {"games", games}}.dump()});
        }

        std::vector<std::string> words = {asked.say("Remove the server " + name, name + " sunucusunu ağdan çıkar"),
                                          forget ? asked.say("Its name is free for a new server after that", "Adı bundan sonra yeni bir sunucu için boşta")
                                                 : asked.say("Its name is never let in again", "Adı bir daha ağa alınmaz")};

        if (games > 0)
        {
            words.push_back(asked.say(games == 1 ? "1 game has its home there" : std::format("{} games have their home there", games), std::format("{} oyunun evi orada", games)));
        }

        return words;
    }

    Words end_update(const Asked &asked)
    {
        std::string name = text_field(asked.body, "name");
        auto deadline = number_field(asked.body, "deadline");

        if (name.empty() || !deadline)
        {
            return refused(400, "invalid_request");
        }

        if (name != asked.settings.node_name && !is_member(asked.database, name))
        {
            return refused(404, "member_not_found");
        }

        bool now = *deadline <= now_milliseconds();

        return std::vector<std::string>{asked.say("Close the rooms of the server " + name + " for its update", name + " sunucusunun odalarını güncellemesi için kapat"),
                                        now ? asked.say("At once, whoever plays there", "Hemen, içinde oynayan olsa da")
                                            : asked.say("At " + time_text(*deadline) + " UTC", time_text(*deadline) + " UTC'de")};
    }

    Words invite_server(const Asked &asked)
    {
        std::string name = trimmed(text_field(asked.body, "name"));

        while (name.ends_with('/'))
        {
            name.pop_back();
        }

        if (name.empty())
        {
            return std::vector<std::string>{asked.say("Make a code that lets one new server join the network", "Ağa yeni bir sunucu alacak bir kod üret")};
        }

        // Known before anybody looks for a code of the app
        bool member = is_member(asked.database, name);

        if (member && !flag_field(asked.body, "again").value_or(false))
        {
            return refused(409, "name_taken");
        }

        if (!asked.database.query("SELECT 1 FROM network_removed WHERE name = $1", {name}).empty())
        {
            return refused(409, "name_removed");
        }

        std::vector<std::string> words = {asked.say("Make a code that lets the server " + in_quotes(name) + " join the network", in_quotes(name) + " sunucusunu ağa alacak bir kod üret")};

        if (member)
        {
            words.push_back(asked.say("The keys it has now open nothing from then on, it is out until it joins with the code", "Şu anki anahtarları o andan sonra hiçbir şeyi açmaz, kodla katılana kadar ağın dışında"));
        }

        return words;
    }

    Words renew_keys(const Asked &asked)
    {
        return std::vector<std::string>{asked.say("Make new keys for every server of the network", "Ağdaki bütün sunucular için yeni anahtarlar üret")};
    }

    Words lift_rest(const Asked &asked)
    {
        std::string member = text_field(asked.body, "member");
        std::string game = text_field(asked.body, "game");
        std::string account = text_field(asked.body, "account");

        if (member != asked.settings.node_name && !is_member(asked.database, member))
        {
            return refused(404, "member_not_found");
        }

        if (!game.empty())
        {
            auto rows = asked.database.query("SELECT name FROM games WHERE id = $1", {ansekai::db::id(game)});
            std::string name = in_quotes(rows.empty() ? game : *rows.front()[0]);

            return std::vector<std::string>{asked.say("Let the code of the game " + name + " run again on the server " + member, name + " oyununun kodu " + member + " sunucusunda yeniden çalışsın")};
        }

        std::string name = account_of(asked.database, account).value_or(in_quotes(account));

        return std::vector<std::string>{asked.say("Let the code of all games of " + name + " run again on the server " + member,
                                                  name + " hesabının bütün oyunlarının kodu " + member + " sunucusunda yeniden çalışsın")};
    }

    // What becomes of new games when a server takes none anymore: they go to the others of its region, or the region is closed
    Words take_games(const Asked &asked)
    {
        std::string name = text_field(asked.body, "name");
        auto takes = flag_field(asked.body, "takes");

        if (name.empty() || !takes)
        {
            return refused(400, "invalid_request");
        }

        auto own = asked.database.query("SELECT region, (SELECT count(*) FROM games WHERE home = $1 AND deleted_at IS NULL) FROM network_members WHERE name = $1", {name});

        if (own.empty())
        {
            return refused(404, "member_not_found");
        }

        const std::string &region = *own.front()[0];

        if (*takes)
        {
            return std::vector<std::string>{asked.say("Let new games of " + region + " open on the server " + name, region + " bölgesinin yeni oyunları " + name + " sunucusunda açılabilsin")};
        }

        std::vector<std::string> words = {asked.say("Open no new games on the server " + name, name + " sunucusunda yeni oyun açılmasın")};

        if (auto games = std::stoll(*own.front()[1]); games > 0)
        {
            words.push_back(asked.say(games == 1 ? "The game that lives there goes on as it is" : std::format("The {} games that live there go on as they are", games),
                                      std::format("Orada yaşayan {} oyun aynen çalışmaya devam eder", games)));
        }

        auto others = asked.database.query("SELECT name, region = $2 FROM network_members WHERE name <> $1 AND takes_games AND region <> '' ORDER BY joined_at, name", {name, region});
        std::string near;
        int count = 0;

        for (const auto &row : others)
        {
            if (*row[1] == "t" && count++ < kMostNames)
            {
                near += (near.empty() ? "" : ", ") + *row[0];
            }
        }

        if (count > kMostNames)
        {
            near += asked.say(std::format(" and {} more", count - kMostNames), std::format(" ve {} sunucu daha", count - kMostNames));
        }

        if (others.empty())
        {
            words.push_back(asked.say("No other server takes new games, nobody can create a game then", "Yeni oyun kabul eden başka sunucu yok, o zaman kimse oyun oluşturamaz"));
        }
        else if (near.empty())
        {
            words.push_back(asked.say("No other server of " + region + " takes new games, nobody can pick the region then",
                                      region + " bölgesinde yeni oyun kabul eden başka sunucu yok, o zaman kimse bu bölgeyi seçemez"));
        }
        else
        {
            words.push_back(asked.say("New games of " + region + " go to " + near + " then", region + " bölgesinin yeni oyunları o zaman şuraya gider: " + near));
        }

        return words;
    }

    Words change_scylla(const Asked &asked)
    {
        std::string user = text_field(asked.body, "user");
        bool password = !text_field(asked.body, "password").empty();

        if (user.empty() && password)
        {
            return refused(400, "invalid_login");
        }

        if (user.empty())
        {
            return std::vector<std::string>{asked.say("Take the login of ScyllaDB away from every server", "ScyllaDB girişini bütün sunuculardan kaldır")};
        }

        // The password itself is in no mail
        return std::vector<std::string>{asked.say("Change the login of ScyllaDB on every server", "ScyllaDB girişini bütün sunucularda değiştir"),
                                        password ? asked.say("The user " + in_quotes(user) + " with a new password", in_quotes(user) + " kullanıcısı, yeni bir şifreyle")
                                                 : asked.say("The user " + in_quotes(user) + ", the password stays", in_quotes(user) + " kullanıcısı, şifre aynı kalır")};
    }

    Words change_transport(const Asked &asked)
    {
        std::string transport = text_field(asked.body, "transport");

        if (!ansekai::network::peers::transport_from(transport))
        {
            return refused(400, "invalid_transport");
        }

        std::ranges::transform(transport, transport.begin(), [](unsigned char letter) { return static_cast<char>(std::toupper(letter)); });

        return std::vector<std::string>{asked.say("Let the servers call each other over " + transport, "Sunucular birbirini " + transport + " üzerinden arasın")};
    }

    // What the setup of this server and the settings of the site have in common
    std::optional<std::string> public_words(const Asked &asked)
    {
        auto wanted = flag_field(asked.body, "public");

        if (!wanted || *wanted == asked.settings.is_public)
        {
            return std::nullopt;
        }

        return *wanted ? asked.say("Let everybody open the site", "Siteyi herkes açabilsin") : asked.say("Close the site, only this machine can open it", "Siteyi kapat, yalnız bu makine açabilsin");
    }

    Words change_setup(const Asked &asked)
    {
        std::vector<std::string> words = {asked.say("Change the setup of this server", "Bu sunucunun kurulumunu değiştir")};
        std::string name = trimmed(text_field(asked.body, "name"));
        std::string region = trimmed(text_field(asked.body, "region"));
        std::string language = text_field(asked.body, "language");

        if (!name.empty() && name != asked.settings.node_name)
        {
            words.push_back(asked.say("Its name becomes " + in_quotes(name), "Adı " + in_quotes(name) + " olsun"));
        }

        if (!region.empty() && region != asked.settings.region)
        {
            words.push_back(asked.say("Its region becomes " + in_quotes(region), "Bölgesi " + in_quotes(region) + " olsun"));
        }

        if (auto line = public_words(asked))
        {
            words.push_back(*line);
        }

        if (auto landing = flag_field(asked.body, "landing"); landing && *landing != asked.settings.landing)
        {
            words.push_back(*landing ? asked.say("Show the landing page", "Açılış sayfasını göster") : asked.say("Hide the landing page", "Açılış sayfasını gizle"));
        }

        if ((language == "tr" || language == "en") && language != asked.settings.language)
        {
            words.push_back(language == "tr" ? asked.say("Its language becomes Turkish", "Dili Türkçe olsun") : asked.say("Its language becomes English", "Dili İngilizce olsun"));
        }

        if (words.size() == 1)
        {
            words.push_back(asked.say("Everything in it stays as it is", "İçindeki her şey olduğu gibi kalır"));
        }

        return words;
    }

    // What a press after a main came back can do to money and to accounts. Looking everything up again does nothing by itself
    bool decides_office(const json &body, const Settings &)
    {
        std::string action = text_field(body, "action");

        return action == "charge" || action == "send" || action == "ours" || action == "theirs";
    }

    Words decide_office(const Asked &asked)
    {
        std::string action = text_field(asked.body, "action");
        std::string id = text_field(asked.body, "id");
        std::string server = text_field(asked.body, "server");

        if (action == "charge")
        {
            return std::vector<std::string>{asked.say("Let charges go out again", "Ücretler yeniden alınmaya başlasın"),
                                            asked.say("A payment that couldn't be compared may be taken once more", "Karşılaştırılamayan bir ödeme bir kez daha alınabilir")};
        }

        if (action == "send")
        {
            auto account = ansekai::office::round::account_of_charge(asked.database, id);

            return account ? Words(std::vector<std::string>{asked.say("Charge " + *account + " again, charge " + id, *account + " hesabından " + id + " numaralı ücreti yeniden al"),
                                                            asked.say("Only when the machine of before is off for good", "Yalnızca önceki makine kalıcı olarak kapalıysa")})
                           : refused(404, "charge_not_found");
        }

        auto account = id.empty() ? std::nullopt : account_of(asked.database, id);

        if (action == "ours" && id.empty() && is_member(asked.database, server))
        {
            return std::vector<std::string>{asked.say("Keep every account as it is on this server, whatever " + server + " says", server + " ne derse desin bütün hesaplar bu sunucudaki gibi kalsın")};
        }

        if (!account)
        {
            return refused(404, "account_not_found");
        }

        return std::vector<std::string>{action == "ours" ? asked.say("Keep the account " + *account + " as it is on this server", *account + " hesabı bu sunucudaki gibi kalsın")
                                                         : asked.say("Take the hold and the limit of the account " + *account + " over from the other server", *account + " hesabının engelini ve limitini diğer sunucudan al")};
    }

    Words change_rollout(const Asked &asked)
    {
        auto rows = asked.database.query("SELECT sequence, version FROM rollouts WHERE state IN ('running', 'paused', 'failed') ORDER BY sequence DESC LIMIT 1");

        if (rows.empty())
        {
            return refused(409, "no_rollout");
        }

        std::string action = text_field(asked.body, "action");
        const std::string &version = *rows.front()[1];

        if (action == "pause")
        {
            return std::vector<std::string>{asked.say("Hold back the release " + version, version + " sürümünü durdur"),
                                            asked.say("No other server takes it until it goes on", "Devam edene kadar başka hiçbir sunucu onu almaz")};
        }

        if (action == "resume")
        {
            return std::vector<std::string>{asked.say("Let the release " + version + " go on to the servers", version + " sürümü sunuculara gitmeye devam etsin")};
        }

        if (action == "retry" || action == "skip")
        {
            std::string name = text_field(asked.body, "name");

            if (asked.database.query("SELECT 1 FROM rollout_members WHERE sequence = $1::bigint AND name = $2", {*rows.front()[0], name}).empty())
            {
                return refused(404, "member_not_found");
            }

            return std::vector<std::string>{action == "retry" ? asked.say("Try the release " + version + " again on the server " + name, version + " sürümünü " + name + " sunucusunda yeniden dene")
                                                              : asked.say("Leave the server " + name + " out of the release " + version, name + " sunucusunu " + version + " sürümünün dışında bırak")};
        }

        auto wave = number_field(asked.body, "wave");
        auto canary = number_field(asked.body, "canaryMinutes");

        if (action != "settings")
        {
            return refused(400, "invalid_action");
        }

        if (!wave || !canary)
        {
            return refused(400, "invalid_settings");
        }

        return std::vector<std::string>{asked.say("Change how the release " + version + " goes out", version + " sürümünün nasıl dağıldığını değiştir"),
                                        asked.say("To " + counted(*wave, "server", "servers") + " at once", std::format("Aynı anda {} sunucuya", *wave)),
                                        asked.say("The first one runs it alone for " + counted(*canary, "minute", "minutes"), std::format("İlk sunucu onu {} dakika tek başına çalıştırır", *canary))};
    }

    /**
     * The words of the accounts
     */
    Words hold_account(const Asked &asked)
    {
        std::string status = text_field(asked.body, "status");
        std::string reason = text_field(asked.body, "reason");
        auto days = number_field(asked.body, "days");
        auto account = account_of(asked.database, text_field(asked.body, "userId"));

        if (status != "active" && status != "suspended" && status != "banned")
        {
            return refused(400, "invalid_request");
        }

        if (!account)
        {
            return refused(404, "user_not_found");
        }

        if (!asked.database.query("SELECT 1 FROM users WHERE id = $1 AND is_admin", {ansekai::db::id(text_field(asked.body, "userId"))}).empty())
        {
            return refused(400, "cannot_hold_admin");
        }

        if (status == "active")
        {
            return std::vector<std::string>{asked.say("Open the account " + *account + " again", *account + " hesabını yeniden aç")};
        }

        std::string time = days ? asked.say(" for " + counted(*days, "day", "days"), std::format("{} gün ", *days)) : asked.say(" for good", "süresiz ");
        std::vector<std::string> words = {status == "banned" ? asked.say("Ban the account " + *account + time, *account + " hesabını " + time + "banla")
                                                             : asked.say("Suspend the account " + *account + time, *account + " hesabını " + time + "askıya al")};

        if (!reason.empty())
        {
            words.push_back(asked.say("Reason: ", "Sebep: ") + in_quotes(reason));
        }

        return words;
    }

    // A plan for some months, given to an account or to the people of a jam
    std::optional<std::string> months_of_plan(const Asked &asked, const std::string &plan)
    {
        auto months = number_field(asked.body, "months");

        if (!months || *months < 1 || !ansekai::auth::choosable_plan(plan))
        {
            return std::nullopt;
        }

        return asked.say(std::format("the plan {} for {}", plan_label(plan), counted(*months, "month", "months")), std::format("{} ay {} planı", *months, plan_label(plan)));
    }

    Words gift_account(const Asked &asked)
    {
        auto account = account_of(asked.database, text_field(asked.body, "userId"));
        auto gift = months_of_plan(asked, text_field(asked.body, "plan"));

        if (!account)
        {
            return refused(404, "user_not_found");
        }

        if (!gift)
        {
            return refused(400, "invalid_request");
        }

        return std::vector<std::string>{asked.say("Give " + *account + " " + *gift, *account + " hesabına " + *gift + " ver")};
    }

    Words end_plan(const Asked &asked)
    {
        auto account = account_of(asked.database, text_field(asked.body, "userId"));

        if (!account)
        {
            return refused(404, "user_not_found");
        }

        std::string plan = plan_label(*asked.database.query("SELECT plan FROM users WHERE id = $1", {ansekai::db::id(text_field(asked.body, "userId"))}).front()[0]);

        return std::vector<std::string>{asked.say("End the plan " + plan + " of " + *account, *account + " hesabının " + plan + " planını bitir")};
    }

    Words approve_plan(const Asked &asked)
    {
        auto rows = asked.database.query("SELECT user_id, plan, status FROM plan_requests WHERE id = $1", {ansekai::db::id(text_field(asked.body, "id"))});

        if (rows.empty())
        {
            return refused(404, "request_not_found");
        }

        if (*rows.front()[2] != "pending")
        {
            return refused(409, "already_decided");
        }

        std::string plan = text_field(asked.body, "plan").empty() ? *rows.front()[1] : text_field(asked.body, "plan");
        std::string account = account_of(asked.database, *rows.front()[0]).value_or("");
        auto gift = months_of_plan(asked, plan);

        if (!gift)
        {
            return refused(400, "invalid_gift");
        }

        return std::vector<std::string>{asked.say("Give " + account + " " + *gift, account + " hesabına " + *gift + " ver"),
                                        asked.say("It asked for " + plan_label(*rows.front()[1]), plan_label(*rows.front()[1]) + " istedi")};
    }

    bool approves(const json &body, const Settings &)
    {
        return text_field(body, "decision") == "approve";
    }

    /**
     * The words of the payments
     */
    bool moves_payments(const json &body, const Settings &)
    {
        return body.contains("enabled") || body.contains("environment");
    }

    Words change_payments(const Asked &asked)
    {
        if (asked.body.contains("enabled"))
        {
            auto enabled = flag_field(asked.body, "enabled");

            if (!enabled)
            {
                return refused(400, "invalid_enabled");
            }

            return std::vector<std::string>{*enabled ? asked.say("Turn payments on", "Ödemeleri aç") : asked.say("Turn payments off", "Ödemeleri kapat")};
        }

        std::string environment = text_field(asked.body, "environment");
        bool live = environment == "production";

        // Of a page from before the prices moved to the plans, the route refuses it too
        if (asked.body.contains("sell") || asked.body.contains("trials"))
        {
            return refused(400, "invalid_request");
        }

        if (!live && environment != "sandbox")
        {
            return refused(400, "invalid_environment");
        }

        return std::vector<std::string>{live ? asked.say("Move payments to production, real cards are charged", "Ödemeleri canlı ortama al, gerçek kartlardan para çekilir")
                                             : asked.say("Move payments to the sandbox, no real money moves", "Ödemeleri test ortamına al, gerçek para çekilmez")};
    }

    /**
     * The words of the mails of games
     */
    Words switch_mail(const Asked &asked)
    {
        return std::vector<std::string>{flag_field(asked.body, "on").value_or(false) ? asked.say("Let games send mails from our addresses", "Oyunlar bizim adreslerimizden mail atabilsin")
                                                                                     : asked.say("Stop the mails of games from our addresses", "Oyunların bizim adreslerimizden attığı mailleri durdur")};
    }

    Words limit_words(const Asked &asked, const char *field)
    {
        auto account = account_of(asked.database, text_field(asked.body, "userId"));
        int64_t number = number_field(asked.body, field).value_or(0);

        if (!account)
        {
            return refused(404, "user_not_found");
        }

        if (number <= 0)
        {
            return std::vector<std::string>{asked.say("Give " + *account + " the mails a day of its plan again", *account + " yine planının günlük mail sayısını kullansın")};
        }

        return std::vector<std::string>{asked.say(std::format("Let {} send {} a day", *account, counted(number, "mail", "mails")), std::format("{} günde {} mail atabilsin", *account, number))};
    }

    Words approve_limit(const Asked &asked)
    {
        return limit_words(asked, "granted");
    }

    Words change_limit(const Asked &asked)
    {
        return limit_words(asked, "perDay");
    }

    Words stop_mails(const Asked &asked)
    {
        auto account = account_of(asked.database, text_field(asked.body, "userId"));

        if (!account)
        {
            return refused(404, "user_not_found");
        }

        return std::vector<std::string>{flag_field(asked.body, "stopped").value_or(false) ? asked.say("Stop the mails of " + *account, *account + " hesabının maillerini durdur")
                                                                                          : asked.say("Let " + *account + " send mails again", *account + " yeniden mail atabilsin")};
    }

    Words close_name(const Asked &asked)
    {
        std::string name = text_field(asked.body, "name");
        auto rows = asked.database.query("SELECT COALESCE(g.name, '') FROM ready_names n LEFT JOIN games g ON g.id = n.game_id WHERE n.name = $1", {name});

        if (rows.empty())
        {
            return refused(404, "name_not_found");
        }

        std::vector<std::string> words = {asked.say("Take the mail address " + name + " away for good", name + " mail adresini kalıcı olarak kapat")};

        if (!rows.front()[0]->empty())
        {
            words.push_back(asked.say("The game " + in_quotes(*rows.front()[0]) + " has it", in_quotes(*rows.front()[0]) + " oyununda"));
        }

        return words;
    }

    /**
     * The words of the game jams
     */
    std::optional<std::string> jam_of(Database &database, const std::string &id)
    {
        auto rows = database.query("SELECT name FROM jams WHERE id = $1", {ansekai::db::id(id)});

        return rows.empty() ? std::nullopt : std::optional(in_quotes(*rows.front()[0]));
    }

    Words save_jam(const Asked &asked)
    {
        std::string id = text_field(asked.body, "id");
        std::string name = trimmed(text_field(asked.body, "name"));
        std::string ends = trimmed(text_field(asked.body, "endsAt"));
        auto seats = number_field(asked.body, "seats");
        auto before = id.empty() ? std::nullopt : jam_of(asked.database, id);

        if (!id.empty() && !before)
        {
            return refused(404, "unknown_jam");
        }

        if (name.empty())
        {
            return refused(400, "invalid_name");
        }

        std::vector<std::string> words = {before ? asked.say("Change the game jam " + *before, *before + " game jam'ini değiştir")
                                                 : asked.say("Make the game jam " + in_quotes(name), in_quotes(name) + " game jam'ini aç")};

        if (before && *before != in_quotes(name))
        {
            words.push_back(asked.say("Its name becomes " + in_quotes(name), "Adı " + in_quotes(name) + " olsun"));
        }

        if (!ends.empty())
        {
            words.push_back(asked.say("It ends at " + moment_text(ends), "Bitişi: " + moment_text(ends)));
        }

        if (seats)
        {
            words.push_back(asked.say("Up to " + counted(*seats, "account", "accounts") + " take part", std::format("En çok {} hesap katılır", *seats)));
        }

        if (auto limits = asked.body.find("limits"); limits != asked.body.end() && limits->is_object())
        {
            std::string given;
            bool all = true;

            // A limit that is empty or zero is the one of the plan
            auto line = [&](const char *field, auto say)
            {
                if (int64_t count = number_field(*limits, field).value_or(0); count > 0)
                {
                    given += (given.empty() ? "" : ", ") + say(count);
                }
                else
                {
                    all = false;
                }
            };

            line("loops", [&](int64_t count) { return asked.say(counted(count, "loop", "loops"), std::format("{} döngü", count)); });
            line("loopTicks", [&](int64_t count) { return asked.say(std::format("loops at {} a second", counted(count, "tick", "ticks")), std::format("döngüler saniyede {} tick", count)); });
            line("rooms", [&](int64_t count) { return asked.say(counted(count, "room", "rooms"), std::format("{} oda", count)); });
            line("roomTicks", [&](int64_t count) { return asked.say(std::format("rooms at {} a second", counted(count, "tick", "ticks")), std::format("odalar saniyede {} tick", count)); });

            if (given.empty())
            {
                words.push_back(asked.say("The game for the jam has the limits of the plan", "Jam için açılan oyunun limitleri plandaki gibi"));
            }
            else
            {
                words.push_back(asked.say("The game for the jam: ", "Jam için açılan oyun: ") + given + (all ? "" : asked.say(", the rest like the plan", ", gerisi plandaki gibi")));
            }
        }

        return words;
    }

    Words delete_jam(const Asked &asked)
    {
        std::string id = text_field(asked.body, "id");
        auto jam = jam_of(asked.database, id);

        if (!jam)
        {
            return refused(404, "unknown_jam");
        }

        if (!asked.database.query("SELECT 1 FROM jam_members WHERE jam_id = $1 AND removed_at IS NULL LIMIT 1", {ansekai::db::id(id)}).empty())
        {
            return refused(409, "has_members");
        }

        return std::vector<std::string>{asked.say("Delete the game jam " + *jam, *jam + " game jam'ini sil")};
    }

    Words gift_jam(const Asked &asked)
    {
        auto jam = jam_of(asked.database, text_field(asked.body, "id"));
        std::string audience = text_field(asked.body, "audience");
        auto cents = number_field(asked.body, "cents");

        if (!jam)
        {
            return refused(404, "unknown_jam");
        }

        auto gift = cents && *cents > 0 ? std::optional(asked.say(std::format("${}.{:02} of balance", *cents / 100, *cents % 100), std::format("${}.{:02} bakiye", *cents / 100, *cents % 100)))
                                        : months_of_plan(asked, text_field(asked.body, "plan"));

        if (!gift)
        {
            return refused(400, asked.body.contains("cents") ? "invalid_amount" : "invalid_gift");
        }

        std::vector<std::string> words;

        if (audience == "one")
        {
            auto account = account_of(asked.database, text_field(asked.body, "userId"));

            if (!account)
            {
                return refused(404, "unknown_member");
            }

            words.push_back(asked.say("Give " + *account + " in the game jam " + *jam + " " + *gift, *jam + " game jam'indeki " + *account + " hesabına " + *gift + " ver"));
        }
        else if (audience == "all" || audience == "game")
        {
            words.push_back(audience == "all" ? asked.say("Give everybody in the game jam " + *jam + " " + *gift, *jam + " game jam'indeki herkese " + *gift + " ver")
                                              : asked.say("Give everybody with a game in the game jam " + *jam + " " + *gift, *jam + " game jam'inde oyunu olan herkese " + *gift + " ver"));
        }
        else
        {
            return refused(400, "invalid_audience");
        }

        words.push_back(flag_field(asked.body, "atEnd").value_or(false) ? asked.say("When the jam ends", "Jam bittiğinde") : asked.say("Right away", "Hemen"));

        return words;
    }

    /**
     * The words of the site
     */
    // The switches of the site that decide who gets in and what people get, each with the words for on and off
    std::vector<std::string> gates_of(const Asked &asked)
    {
        std::vector<std::string> words;

        auto line = [&](const char *field, bool now, std::string on, std::string off)
        {
            if (auto wanted = flag_field(asked.body, field); wanted && *wanted != now)
            {
                words.push_back(*wanted ? std::move(on) : std::move(off));
            }
        };

        if (auto opened = public_words(asked))
        {
            words.push_back(*opened);
        }

        line("signIn", asked.settings.sign_in, asked.say("Let people sign in", "Giriş yapmayı aç"), asked.say("Turn signing in off", "Giriş yapmayı kapat"));
        line("signUp", asked.settings.sign_up, asked.say("Let people sign up", "Kayıt olmayı aç"), asked.say("Turn signing up off", "Kayıt olmayı kapat"));
        line("unlimited", asked.settings.unlimited, asked.say("Give every account the unlimited plan", "Bütün hesaplara sınırsız planı ver"),
             asked.say("Take the unlimited plan away from every account", "Sınırsız planı bütün hesaplardan al"));
        line("preRegistration", asked.settings.pre_registration, asked.say("Let new accounts wait for a yes from the admin", "Yeni hesaplar adminin onayını beklesin"),
             asked.say("Let new accounts in without waiting", "Yeni hesaplar beklemeden açılsın"));

        return words;
    }

    bool moves_gates(const json &body, const Settings &settings)
    {
        auto moves = [&body](const char *field, bool now) { return flag_field(body, field).value_or(now) != now; };

        return moves("public", settings.is_public) || moves("signIn", settings.sign_in) || moves("signUp", settings.sign_up) || moves("unlimited", settings.unlimited) ||
               moves("preRegistration", settings.pre_registration);
    }

    Words change_gates(const Asked &asked)
    {
        auto words = gates_of(asked);

        // One change is its own subject, of many the subject can't name each
        if (words.size() > 1)
        {
            words.insert(words.begin(), asked.say("Change who can use the site", "Siteyi kimlerin kullanabileceğini değiştir"));
        }

        return words;
    }

    Words change_legal(const Asked &asked)
    {
        std::vector<std::string> words = {asked.say("Change who sells on the legal pages", "Yasal sayfalardaki satıcıyı değiştir")};

        for (const auto &[field, english, turkish] : {std::tuple("name", "Name: ", "Ad: "), std::tuple("address", "Address: ", "Adres: "), std::tuple("country", "Country: ", "Ülke: "),
                                                      std::tuple("email", "Email: ", "E-posta: ")})
        {
            if (std::string text = trimmed(text_field(asked.body, field)); !text.empty())
            {
                words.push_back(asked.say(english, turkish) + in_quotes(text));
            }
        }

        if (words.size() == 1)
        {
            words.push_back(asked.say("They name nobody after that", "Bundan sonra kimsenin adı yazmaz"));
        }

        return words;
    }

    Words change_alerts(const Asked &asked)
    {
        std::vector<std::string> words = {asked.say("Change where the alerts of the servers go", "Sunucu uyarılarının nereye gideceğini değiştir")};

        if (asked.body.contains("email"))
        {
            words.push_back(flag_field(asked.body, "email").value_or(false) ? asked.say("To the admins by email", "Adminlere e-posta ile gider") : asked.say("Not by email", "E-posta ile gitmez"));
        }

        // A token and a webhook are secrets, the mail only says that there is another one
        if (auto token = asked.body.find("telegramToken"); token != asked.body.end() && token->is_string())
        {
            words.push_back(token->get<std::string>().empty() ? asked.say("Not to Telegram", "Telegram'a gitmez") : asked.say("To Telegram with another bot", "Telegram'a başka bir botla gider"));
        }

        if (std::string chat = text_field(asked.body, "telegramChat"); !chat.empty())
        {
            words.push_back(asked.say("The chat on Telegram is " + in_quotes(chat), "Telegram'daki sohbet " + in_quotes(chat)));
        }

        if (auto webhook = asked.body.find("discordWebhook"); webhook != asked.body.end() && webhook->is_string())
        {
            words.push_back(webhook->get<std::string>().empty() ? asked.say("Not to Discord", "Discord'a gitmez") : asked.say("To another channel on Discord", "Discord'da başka bir kanala gider"));
        }

        return words;
    }

    Words delete_doc(const Asked &asked)
    {
        auto rows = asked.database.query("SELECT title FROM docs WHERE id = $1", {ansekai::db::id(text_field(asked.body, "id"))});

        if (rows.empty())
        {
            return refused(404, "doc_not_found");
        }

        return std::vector<std::string>{asked.say("Delete the page " + in_quotes(*rows.front()[0]) + " of the docs", "Dokümanlardan " + in_quotes(*rows.front()[0]) + " sayfasını sil")};
    }

    /**
     * The words of the second step
     */
    std::string admin_name(const User &admin)
    {
        return admin.username.empty() ? admin.email : admin.username;
    }

    Words disable_step(const Asked &asked)
    {
        return std::vector<std::string>{asked.say("Turn off the second step of the admin " + admin_name(asked.admin), admin_name(asked.admin) + " admininin ikinci adımını kapat"),
                                        asked.say("The admin side stays closed until another one is set up", "Yenisi kurulana kadar admin tarafı kapalı kalır")};
    }

    Words renew_recovery(const Asked &asked)
    {
        return std::vector<std::string>{asked.say("Make new recovery codes for the admin " + admin_name(asked.admin), admin_name(asked.admin) + " admini için yeni kurtarma kodları üret"),
                                        asked.say("The old ones stop working", "Eskileri artık çalışmaz")};
    }

    // Every POST route of the admin side. The server doesn't start with one that isn't here, so whoever adds a route decides whether it is critical:
    // what takes something away from people, moves money, opens a way in or closes a way to notice it is
    constexpr auto kTable = std::to_array<Action>({
        {"/api/admin/network/remove", Kind::Critical, remove_server},
        {"/api/admin/network/update", Kind::Critical, end_update},
        {"/api/admin/network/invite", Kind::Critical, invite_server},
        {"/api/admin/network/renew", Kind::Critical, renew_keys},
        {"/api/admin/network/lift", Kind::Critical, lift_rest},
        {"/api/admin/network/scylla", Kind::Critical, change_scylla},
        {"/api/admin/network/transport", Kind::Critical, change_transport},
        {"/api/admin/network/games", Kind::Critical, take_games},
        {"/api/admin/network/rollout", Kind::Critical, change_rollout},
        {"/api/admin/network/office", Kind::Sometimes, decide_office, decides_office},
        {"/api/admin/network/uninvite", Kind::Plain},
        {"/api/admin/network/usage/decide", Kind::Critical},
        {"/api/admin/setup", Kind::Critical, change_setup},

        {"/api/admin/users/hold", Kind::Critical, hold_account},
        {"/api/admin/users/gift", Kind::Critical, gift_account},
        {"/api/admin/users/cancel-plan", Kind::Critical, end_plan},
        {"/api/admin/plan-requests/decide", Kind::Sometimes, approve_plan, approves},
        {"/api/admin/pre-registrations/decide", Kind::Plain},

        {"/api/admin/payments", Kind::Sometimes, change_payments, moves_payments},
        {"/api/admin/plans/create", Kind::Critical},
        {"/api/admin/plans/save", Kind::Critical},
        {"/api/admin/plans/sell", Kind::Critical},
        {"/api/admin/plans/delete", Kind::Critical},
        {"/api/admin/plans/change", Kind::Plain},
        {"/api/admin/plans/stop", Kind::Plain},
        {"/api/admin/plans/trial", Kind::Plain},

        {"/api/admin/mail/switch", Kind::Critical, switch_mail},
        {"/api/admin/mail/decide", Kind::Sometimes, approve_limit, approves},
        {"/api/admin/mail/limit", Kind::Critical, change_limit},
        {"/api/admin/mail/stop", Kind::Critical, stop_mails},
        {"/api/admin/mail/name", Kind::Critical, close_name},
        {"/api/admin/mail/check", Kind::Plain},
        {"/api/admin/mail/mailbox", Kind::Plain},
        {"/api/admin/mail/counts", Kind::Plain},

        {"/api/admin/jams/save", Kind::Critical, save_jam},
        {"/api/admin/jams/delete", Kind::Critical, delete_jam},
        {"/api/admin/jams/gift", Kind::Critical, gift_jam},
        {"/api/admin/jams/gift/cancel", Kind::Plain},
        {"/api/admin/jams/look", Kind::Plain},
        {"/api/admin/jams/logo", Kind::Plain},
        {"/api/admin/jams/code", Kind::Plain},
        {"/api/admin/jams/member", Kind::Plain},

        {"/api/admin/settings", Kind::Sometimes, change_gates, moves_gates},
        {"/api/admin/legal", Kind::Critical, change_legal},
        {"/api/admin/content", Kind::Plain},
        {"/api/admin/hero", Kind::Plain},
        {"/api/admin/hero/upload", Kind::Plain},

        {"/api/admin/alerts", Kind::Critical, change_alerts},
        {"/api/admin/alerts/test", Kind::Plain},

        {"/api/admin/docs/delete", Kind::Critical, delete_doc},
        {"/api/admin/docs/create", Kind::Plain},
        {"/api/admin/docs/save", Kind::Plain},
        {"/api/admin/docs/move", Kind::Plain},

        {"/api/admin/incidents/save", Kind::Plain},
        {"/api/admin/incidents/close", Kind::Plain},
        {"/api/admin/incidents/delete", Kind::Plain},
        {"/api/admin/incidents/clear-day", Kind::Plain},

        {"/api/admin/operations/listings", Kind::Plain},
        {"/api/admin/operations/listings/delete", Kind::Plain},
        {"/api/admin/operations/servers", Kind::Plain},
        {"/api/admin/operations/servers/delete", Kind::Plain},
        {"/api/admin/operations/check", Kind::Plain},

        {"/api/admin/second-factor/disable", Kind::Critical, disable_step},
        {"/api/admin/second-factor/recovery", Kind::Critical, renew_recovery},
        {"/api/admin/second-factor/start", Kind::Plain},
        {"/api/admin/second-factor/confirm", Kind::Plain},

        // They ask by themselves
        {"/api/admin/unlock", Kind::Plain},
        {"/api/admin/unlock/code", Kind::Plain},
        {"/api/admin/confirm", Kind::Plain},
        {"/api/admin/lock", Kind::Plain},
    });

    // Words of modules that know their things better, filled before the server runs and only read after it
    std::map<std::string, ansekai::site::critical::Describe, std::less<>> described;

    const Action *action_of(std::string_view path)
    {
        auto found = std::ranges::find(kTable, path, &Action::path);

        return found == kTable.end() ? nullptr : &*found;
    }

    bool is_critical(const Action &action, const json &body, const Settings &settings)
    {
        return action.kind == Kind::Critical || (action.kind == Kind::Sometimes && action.asks(body, settings));
    }

    bool has_words(const Action &action)
    {
        return action.words != nullptr || described.contains(action.path);
    }

    Words words_of(Database &database, const Action &action, const json &body, const User &admin)
    {
        auto settings = ansekai::site::settings();
        bool tr = settings->language == "tr";
        auto own = described.find(action.path);
        Words words = own != described.end() ? own->second(database, body, tr) : action.words({database, body, *settings, admin, tr});

        // A mail that says nothing would be a code for anything
        if (words && words->empty())
        {
            return refused(400, "invalid_request");
        }

        return words;
    }

    // An action without a body and one with an empty object are the same request
    json body_of(std::string_view text)
    {
        return text.empty() ? json::object() : ansekai::core::parse_json(text);
    }

    std::string session_of(const Request &request)
    {
        return ansekai::auth::sha256_hex(request.cookie(kSessionCookie));
    }

    // The whole request in one number: a code opens this one, for this admin in this session. The ticket is part of it, so somebody with a copy of
    // the database can't try passwords against a request that holds one
    std::string digest_of(const std::string &ticket_hash, std::string_view path, std::string_view query, const json &body, const User &admin, const std::string &session)
    {
        return ansekai::auth::sha256_hex(ticket_hash + "\nPOST\n" + std::string(path) + "\n" + std::string(query) + "\n" + admin.id + "\n" + session + "\n" + body.dump());
    }

    std::string code_hash(const std::string &ticket_hash, const std::string &digest, const std::string &code)
    {
        return ansekai::auth::sha256_hex(ticket_hash + ":" + digest + ":" + code);
    }

    // The answer to an admin that got enough mails: each code lives ten minutes, so there is room again when the oldest one ran out
    std::optional<Response> no_room_for_mail(Database &database, const std::string &user_id)
    {
        auto rows = database.query(std::format("SELECT count(*), COALESCE(GREATEST(1, ceil(extract(epoch FROM min(created_at) + interval '{0} minutes' - now()))), 1)::int FROM "
                                               "(SELECT created_at FROM admin_confirms WHERE user_id = $1 AND created_at > now() - interval '{0} minutes' ORDER BY created_at DESC LIMIT {1}) lately",
                                               kLifeMinutes, kMails),
                                   {user_id});

        if (std::stoi(*rows.front()[0]) < kMails)
        {
            return std::nullopt;
        }

        int wait = std::stoi(*rows.front()[1]);

        return Response{.status = 429, .body = json{{"error", "too_many_mails"}, {"retryAfter", wait}}.dump(), .headers = {{"Retry-After", std::to_string(wait)}}};
    }

    // What the mails of the admin side say besides the words
    json mail_values(const Request &request, const User &admin, const std::vector<std::string> &words)
    {
        auto now = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now());

        return {{"words", words},
                {"account", admin.username.empty() || admin.email.empty() ? admin_name(admin) : admin.username + " (" + admin.email + ")"},
                {"address", ansekai::mail::client_address(request)},
                {"time", std::format("{:%Y-%m-%d %H:%M}", now)}};
    }

    // Keep a ticket for a request and mail its code, the ticket goes to the panel
    std::expected<std::string, Response> open_ticket(Database &database, const Request &request, const User &admin, const char *kind, std::string_view path, const json &body,
                                                     const std::vector<std::string> &words)
    {
        std::string ticket = ansekai::auth::random_token(kTicketBytes);
        std::string ticket_hash = ansekai::auth::sha256_hex(ticket);
        std::string session = session_of(request);
        std::string digest = digest_of(ticket_hash, path, "", body, admin, session);
        std::string code = ansekai::auth::new_code();

        {
            ansekai::db::Transaction transaction(database);

            // Two that ask at once count one after the other
            ansekai::db::line_up(database, "admin confirm " + admin.id);
            database.query("DELETE FROM admin_confirms WHERE expires_at < now()");

            if (auto full = no_room_for_mail(database, admin.id))
            {
                return std::unexpected(std::move(*full));
            }

            database.query(std::format("INSERT INTO admin_confirms (ticket_hash, user_id, session_hash, access_epoch, kind, digest, words, code_hash, expires_at) "
                                       "VALUES ($1, $2::uuid, $3, $4::int, $5, $6, $7::jsonb, $8, now() + interval '{} minutes')",
                                       kLifeMinutes),
                           {ticket_hash, admin.id, session, std::to_string(admin.access_epoch), kind, digest, json(words).dump(), code_hash(ticket_hash, digest, code)});
            transaction.commit();
        }

        // Without a mail server the one who runs it reads the code in the log
        if (!ansekai::mail::enabled())
        {
            std::cerr << "mail off, the code of the admin side for " << admin_name(admin) << " is " << code << " (" << words.front() << ")" << std::endl;
        }

        json values = mail_values(request, admin, words);

        values["code"] = ansekai::auth::shown_code(code);
        values["minutes"] = kLifeMinutes;
        ansekai::mail::send_to_user(database, admin.id, ansekai::mail::templates::kAdminCode, values);

        return ticket;
    }

    // Why a ticket opens nothing any more. An answer can get lost after the action ran: the same request of the same session learns that it was sent before,
    // else it would be confirmed anew and done twice
    std::unexpected<Response> spent(Database &database, const std::string &ticket_hash, const char *kind, const User &admin, const std::string &session, const std::string &digest)
    {
        auto rows = database.query("SELECT digest FROM admin_confirms WHERE ticket_hash = $1 AND kind = $2 AND kind = 'action' AND used_at IS NOT NULL AND expires_at > now() AND user_id = $3 AND session_hash = $4",
                                   {ticket_hash, kind, admin.id, session});

        return !rows.empty() && ansekai::auth::same_text(*rows.front()[0], digest) ? refused(409, "confirm_done") : refused(410, "code_expired");
    }

    // Take a ticket with its code for a request. The words it was asked with come back, or why it opens nothing
    std::expected<std::vector<std::string>, Response> take_ticket(Database &database, const Request &request, const User &admin, const char *kind, const std::string &ticket,
                                                                  const std::string &code, std::string_view path, std::string_view query, const json &body)
    {
        // The try is taken before anything is compared, in a statement of its own: codes sent at once each take one, the sixth finds none left
        std::string ticket_hash = ansekai::auth::sha256_hex(ticket);
        auto rows = database.query("UPDATE admin_confirms SET attempts = attempts + 1 WHERE ticket_hash = $1 AND kind = $2 AND used_at IS NULL AND expires_at > now() AND attempts < $3::int "
                                   "RETURNING user_id, session_hash, access_epoch, digest, code_hash, words::text",
                                   {ticket_hash, kind, std::to_string(kTries)});

        std::string session = session_of(request);
        std::string digest = digest_of(ticket_hash, path, query, body, admin, session);

        if (rows.empty())
        {
            return spent(database, ticket_hash, kind, admin, session, digest);
        }

        const auto &row = rows.front();

        // Of another admin or another session, or from before a new password
        if (*row[0] != admin.id || *row[1] != session || std::stoi(*row[2]) != admin.access_epoch)
        {
            return refused(410, "code_expired");
        }

        if (!ansekai::auth::same_text(*row[3], digest))
        {
            return refused(409, "confirm_changed");
        }

        if (!ansekai::auth::same_text(*row[4], code_hash(ticket_hash, *row[3], ansekai::auth::letters_of(code))))
        {
            return refused(401, "wrong_code");
        }

        // Two requests with the right code at once: only one of them uses the ticket up
        if (database.query("UPDATE admin_confirms SET used_at = now() WHERE ticket_hash = $1 AND used_at IS NULL AND access_epoch = (SELECT u.access_epoch FROM users u WHERE u.id = user_id) "
                           "RETURNING 1",
                           {ticket_hash})
                .empty())
        {
            return spent(database, ticket_hash, kind, admin, session, digest);
        }

        return ansekai::core::stored_json(*row[5]).get<std::vector<std::string>>();
    }

    // Every admin hears of a critical action that was done, one that did it with the session of another too
    void tell_done(const json &values)
    {
        auto &database = ansekai::db::thread_connection();

        for (const auto &row : database.query("SELECT id FROM users WHERE is_admin AND COALESCE(email, '') <> ''"))
        {
            ansekai::mail::send_to_user(database, *row[0], ansekai::mail::templates::kAdminDone, values);
        }
    }

    Response unlocked()
    {
        return {.body = json{{"unlocked", true}}.dump()};
    }

    // The first half of opening the admin side: the password and the code of the app, unless the sign in gave both a moment ago, then the mail goes
    Response unlock(const Request &request)
    {
        auto admin = ansekai::site::admin_before_unlock(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (!ansekai::site::second_step_required())
        {
            return unlocked();
        }

        auto &database = ansekai::db::thread_connection();
        std::string_view token = request.cookie(kSessionCookie);
        bool by_mail = !admin->email.empty();

        // Before anything typed is looked at: a code of the app that was used up for nothing leaves the admin waiting for the next one
        if (by_mail)
        {
            if (auto full = no_room_for_mail(database, admin->id))
            {
                return *full;
            }
        }

        if (!by_mail || !ansekai::auth::admin_session(database, token).ready)
        {
            if (auto wrong = ansekai::auth::second_factor::ask(database, *admin, text_field(body, "password"), text_field(body, "second")))
            {
                return *wrong;
            }
        }

        // There is no inbox to ask yet, the panel asks for an email before anything else
        if (!by_mail)
        {
            return ansekai::auth::open_admin(database, token) ? unlocked() : error_response(404, "not_found");
        }

        bool tr = ansekai::site::settings()->language == "tr";
        std::vector<std::string> words = {tr ? std::format("{} saatliğine admin tarafını aç", ansekai::auth::kAdminHours) : std::format("Open the admin side for {} hours", ansekai::auth::kAdminHours)};
        auto ticket = open_ticket(database, request, *admin, "unlock", kUnlock, json::object(), words);

        if (!ticket)
        {
            return ticket.error();
        }

        return {.body = json{{"ticket", *ticket}, {"email", ansekai::auth::masked_email(admin->email)}, {"minutes", kLifeMinutes}}.dump()};
    }

    // The second half: the code of the mail
    Response unlock_code(const Request &request)
    {
        auto admin = ansekai::site::admin_before_unlock(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json body = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        auto &database = ansekai::db::thread_connection();
        auto taken = take_ticket(database, request, *admin, "unlock", text_field(body, "ticket"), text_field(body, "code"), kUnlock, "", json::object());

        if (!taken)
        {
            return taken.error();
        }

        return ansekai::auth::open_admin(database, request.cookie(kSessionCookie)) ? unlocked() : error_response(410, "code_expired");
    }

    Response lock(const Request &request)
    {
        if (!ansekai::site::admin_before_unlock(request))
        {
            return error_response(404, "not_found");
        }

        ansekai::auth::lock_admin(ansekai::db::thread_connection(), request.cookie(kSessionCookie));

        return {.body = "{}"};
    }

    // The code for one critical action. The panel sends the request it is about to make, and gets the words of it as the mail says them
    Response confirm(const Request &request)
    {
        auto admin = ansekai::site::admin_of(request);

        if (!admin)
        {
            return error_response(404, "not_found");
        }

        json asked = ansekai::core::parse_json(request.body);

        if (!ansekai::auth::is_json(request) || !asked.is_object())
        {
            return error_response(400, "invalid_request");
        }

        std::string path = text_field(asked, "path");
        json body = asked.contains("body") && !asked["body"].is_null() ? asked["body"] : json::object();
        const Action *action = action_of(path);

        if (!body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (action == nullptr || !has_words(*action) || !ansekai::site::second_step_required() || !is_critical(*action, body, *ansekai::site::settings()))
        {
            return error_response(400, "not_critical");
        }

        if (admin->email.empty())
        {
            return error_response(409, "admin_email_required");
        }

        // What can't be done and an inbox without room are known before a code of the app is used up
        auto &database = ansekai::db::thread_connection();
        Words words = words_of(database, *action, body, *admin);

        if (!words)
        {
            return words.error();
        }

        if (auto full = no_room_for_mail(database, admin->id))
        {
            return *full;
        }

        // Turning the second step off is the one thing somebody who lost the phone has to do, a recovery code stands for the app there and nowhere else
        using ansekai::auth::second_factor::Codes;

        if (auto wrong = ansekai::auth::second_factor::ask(database, *admin, text_field(asked, "password"), text_field(asked, "second"), path == kDisable ? Codes::AppOrRecovery : Codes::App))
        {
            return *wrong;
        }

        auto ticket = open_ticket(database, request, *admin, "action", path, body, *words);

        if (!ticket)
        {
            return ticket.error();
        }

        return {.body = json{{"ticket", *ticket}, {"words", *words}, {"email", ansekai::auth::masked_email(admin->email)}, {"minutes", kLifeMinutes}}.dump()};
    }
} // namespace

/**
 * The words of a path from its module
 */
void ansekai::site::critical::describe(std::string_view path, Describe words)
{
    described.insert_or_assign(std::string(path), std::move(words));
}

/**
 * A text of the request inside the words
 */
std::string ansekai::site::critical::in_quotes(std::string_view text)
{
    std::string line;
    int letters = 0;

    for (std::size_t index = 0; index < text.size();)
    {
        auto byte = static_cast<unsigned char>(text[index]);
        std::size_t size = byte >= 0xf0 ? 4 : byte >= 0xe0 ? 3 : byte >= 0xc0 ? 2 : 1;
        std::string_view letter = text.substr(index, size);

        index += size;

        if (letters == kMostLetters)
        {
            line += "…";
            break;
        }

        letters++;

        if (unseen(letter))
        {
            line += ' ';
        }
        else
        {
            line += letter == "\"" ? "'" : letter;
        }
    }

    return "\"" + line + "\"";
}

/**
 * Compare the table with the routes
 */
void ansekai::site::critical::check_routes(const Router &router)
{
    for (const auto &route : router.routes())
    {
        if (!route.path.starts_with(kAdminRoutes) || route.method == "GET")
        {
            continue;
        }

        const Action *action = action_of(route.path);
        std::string name = route.method + " " + route.path;

        if (action == nullptr || route.method != "POST")
        {
            throw std::runtime_error(name + " changes something on the admin side and isn't in the table of src/site/critical.cpp");
        }

        if (route.mode == RouteMode::Inline)
        {
            throw std::runtime_error(name + " runs on the network thread, the guard of the admin side isn't asked there");
        }

        if (action->kind != Kind::Plain && route.mode == RouteMode::Stream)
        {
            throw std::runtime_error(name + " is critical and streams its body, no words can say what is in it");
        }

        if (action->kind != Kind::Plain && !has_words(*action))
        {
            throw std::runtime_error(name + " is critical and has no words, its module gives them with critical::describe");
        }
    }

    for (const Action &action : kTable)
    {
        if (std::ranges::none_of(router.routes(), [&action](const auto &route) { return route.method == "POST" && route.path == action.path; }))
        {
            throw std::runtime_error("the table of src/site/critical.cpp has " + std::string(action.path) + ", but no route has it");
        }
    }
}

/**
 * Hold a critical request until it brings its code
 */
Guarded ansekai::site::critical::guard(const Request &request)
{
    if (!second_step_required() || request.method != "POST" || !request.path.starts_with(kAdminRoutes))
    {
        return {};
    }

    const Action *action = action_of(request.path);

    if (action != nullptr && action->kind == Kind::Plain)
    {
        return {};
    }

    auto admin = admin_of(request);

    // The answer of every handler to a stranger. It has to come from here: a session that opens a moment later would pass the check of the handler
    if (!admin || action == nullptr)
    {
        return {.stop = error_response(404, "not_found")};
    }

    json body = body_of(request.body);

    if (!body.is_object())
    {
        return {.stop = error_response(400, "invalid_request")};
    }

    if (!is_critical(*action, body, *settings()))
    {
        return {};
    }

    if (admin->email.empty())
    {
        return {.stop = error_response(409, "admin_email_required")};
    }

    auto &database = ansekai::db::thread_connection();
    std::string_view given = request.header(kConfirmHeader);

    if (given.empty())
    {
        Words words = words_of(database, *action, body, *admin);

        return {.stop = words ? Response{.status = 403, .body = json{{"error", "confirm_required"}, {"words", *words}}.dump()} : words.error()};
    }

    std::size_t dot = given.find('.');
    auto words = take_ticket(database, request, *admin, "action", std::string(given.substr(0, dot)), dot == std::string_view::npos ? "" : std::string(given.substr(dot + 1)), request.path,
                             request.query, body);

    if (!words)
    {
        return {.stop = words.error()};
    }

    // These two write every switch of the site at once. One that somebody else moved since the mail would be turned back without a word about it
    if (action->path == "/api/admin/settings" || action->path == "/api/admin/setup")
    {
        Words now = words_of(database, *action, body, *admin);

        if (!now || *now != *words)
        {
            return {.stop = now ? error_response(409, "confirm_changed") : now.error()};
        }
    }

    return {.answered = [values = mail_values(request, *admin, *words), name = admin_name(*admin), first = words->front()](const Response &answer)
            {
                std::cerr << "the admin " << name << " from " << values["address"].get<std::string>() << ": " << first << ", answered " << answer.status << std::endl;

                if (answer.status < 300)
                {
                    tell_done(values);
                }
            }};
}

/**
 * What the panel learns of the admin side before it is open
 */
json ansekai::site::critical::locked_state(const Request &request, const User &admin)
{
    auto settings = ansekai::site::settings();
    json needs = json::array({"password", "second", "mail"});

    if (admin.email.empty())
    {
        needs = json::array({"password", "second"});
    }
    else if (ansekai::auth::admin_session(ansekai::db::thread_connection(), request.cookie(kSessionCookie)).ready)
    {
        needs = json::array({"mail"});
    }

    return {{"locked", true},
            {"needs", needs},
            {"email", admin.email.empty() ? json(nullptr) : json(ansekai::auth::masked_email(admin.email))},
            {"language", settings->language},
            {"adminPath", settings->admin_path}};
}

/**
 * Add the routes
 */
void ansekai::site::critical::add_routes(Router &router)
{
    router.add("POST", kUnlock, unlock, RouteMode::Blocking);
    router.add("POST", "/api/admin/unlock/code", unlock_code, RouteMode::Blocking);
    router.add("POST", "/api/admin/lock", lock, RouteMode::Blocking);
    router.add("POST", "/api/admin/confirm", confirm, RouteMode::Blocking);
}

/**
 * A new code for the newest ticket
 */
std::optional<ansekai::site::critical::Waiting> ansekai::site::critical::renew_code(Database &database)
{
    auto rows = database.query("SELECT c.ticket_hash, c.digest, c.words::text, COALESCE(NULLIF(u.email, ''), u.username, ''), to_char(c.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD HH24:MI'), "
                               "GREATEST(1, floor(extract(epoch FROM c.expires_at - now()) / 60))::int FROM admin_confirms c JOIN users u ON u.id = c.user_id "
                               "WHERE c.used_at IS NULL AND c.expires_at > now() AND c.attempts < $1::int AND c.access_epoch = u.access_epoch ORDER BY c.created_at DESC LIMIT 1",
                               {std::to_string(kTries)});

    if (rows.empty())
    {
        return std::nullopt;
    }

    const auto &row = rows.front();
    std::string code = ansekai::auth::new_code();

    if (database.query("UPDATE admin_confirms SET code_hash = $2 WHERE ticket_hash = $1 AND used_at IS NULL RETURNING 1", {*row[0], code_hash(*row[0], *row[1], code)}).empty())
    {
        return std::nullopt;
    }

    return Waiting{ansekai::core::stored_json(*row[2]).get<std::vector<std::string>>(), *row[3], *row[4], ansekai::auth::shown_code(code), std::stoi(*row[5])};
}
