#include "ansekai/game_mail/ready.hpp"

#include "ansekai/auth/plans.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/post.hpp"
#include "ansekai/game_mail/ses.hpp"
#include "ansekai/rooms/network.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Handed;
using ansekai::game_mail::Sending;
using ansekai::game_mail::Standing;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kSharePlayers = 75;                 // Of a day in percent, the same as on the page
constexpr std::size_t kMaxSenderName = 60;
constexpr std::size_t kMaxBody = 600 * 1024;      // Of a call between servers, whichever way it takes
constexpr std::chrono::seconds kPatience(8);      // Longer than the main waits for Amazon
constexpr const char *kPlace = "ready";           // Stands where an own account has its server and its login
constexpr const char *kPerDay = "10000000";       // Nobody reads it, the day of an address of ours is counted on the main

namespace
{
    // Roles people answer to, and names of others. One such word in an address is enough
    constexpr auto kRoles = std::to_array<std::string_view>(
        {"admin", "administrator", "root", "support", "help", "helpdesk", "security", "secure", "abuse", "postmaster", "hostmaster", "webmaster", "mailer", "daemon", "noreply", "reply", "billing",
         "bill", "payment", "payments", "pay", "invoice", "refund", "account", "accounts", "login", "signin", "password", "verify", "verification", "official", "staff", "team", "moderator", "mod",
         "legal", "privacy", "compliance", "info", "contact", "service", "system", "sales", "news", "newsletter", "ceo", "hr", "bank", "wallet", "crypto", "gift", "giveaway", "winner", "prize",
         "destek", "guvenlik", "yonetici", "odeme", "fatura", "hesap"});
    constexpr auto kBrands = std::to_array<std::string_view>({"stripe", "paddle", "visa", "gmail", "apple", "icloud", "outlook", "xbox", "sony", "steam", "valve", "mojang", "riot", "valorant", "blizzard",
                                                              "activision", "ubisoft", "rockstar", "discord", "twitch", "youtube", "tiktok", "amazon", "netflix", "itch"});

    // People also write these without a dash: supportteam, accountsecurity
    constexpr auto kLongRoles = std::to_array<std::string_view>({"support", "security", "billing", "administrator", "password", "payment", "official", "helpdesk", "helpcenter", "customerservice"});

    // These count wherever they stand, nothing else is written with them
    constexpr auto kFamous = std::to_array<std::string_view>({"ansekai", "paypal", "mastercard", "google", "microsoft", "playstation", "nintendo", "epicgames", "fortnite", "roblox", "minecraft",
                                                              "facebook", "instagram", "whatsapp", "coinbase", "metamask", "binance"});

    // Letters of other alphabets that nobody tells from a Latin one, and Latin ones with a mark. A name of a game may have them, but not to look like somebody else
    constexpr auto kTwins = std::to_array<std::pair<std::string_view, char>>(
        {{"а", 'a'}, {"в", 'b'}, {"с", 'c'}, {"ԁ", 'd'}, {"е", 'e'}, {"ё", 'e'}, {"һ", 'h'}, {"н", 'h'}, {"і", 'i'}, {"ї", 'i'}, {"ј", 'j'}, {"к", 'k'}, {"ӏ", 'l'}, {"м", 'm'}, {"о", 'o'}, {"р", 'p'},
         {"ѕ", 's'}, {"т", 't'}, {"у", 'y'}, {"х", 'x'}, {"А", 'a'}, {"В", 'b'}, {"С", 'c'}, {"Е", 'e'}, {"Н", 'h'}, {"І", 'i'}, {"Ј", 'j'}, {"К", 'k'}, {"М", 'm'}, {"О", 'o'}, {"Р", 'p'}, {"Ѕ", 's'},
         {"Т", 't'}, {"У", 'y'}, {"Х", 'x'}, {"α", 'a'}, {"ε", 'e'}, {"ι", 'i'}, {"κ", 'k'}, {"ν", 'n'}, {"ο", 'o'}, {"ρ", 'p'}, {"τ", 't'}, {"υ", 'u'}, {"χ", 'x'}, {"Α", 'a'}, {"Β", 'b'}, {"Ε", 'e'},
         {"Η", 'h'}, {"Ι", 'i'}, {"Κ", 'k'}, {"Μ", 'm'}, {"Ν", 'n'}, {"Ο", 'o'}, {"Ρ", 'p'}, {"Τ", 't'}, {"Υ", 'y'}, {"Χ", 'x'}, {"Ζ", 'z'}, {"ı", 'i'}, {"İ", 'i'}, {"ł", 'l'}, {"Ł", 'l'}, {"ø", 'o'},
         {"Ø", 'o'}, {"đ", 'd'}, {"ß", 's'}, {"ş", 's'}, {"Ş", 's'}, {"ś", 's'}, {"š", 's'}, {"ș", 's'}, {"ğ", 'g'}, {"Ğ", 'g'}, {"ñ", 'n'}, {"ń", 'n'}, {"ň", 'n'}, {"ý", 'y'}, {"ÿ", 'y'}, {"ž", 'z'},
         {"ż", 'z'}, {"ź", 'z'}, {"ķ", 'k'}, {"ț", 't'}, {"ť", 't'}, {"ř", 'r'}, {"ç", 'c'}, {"Ç", 'c'}, {"ć", 'c'}, {"č", 'c'}});

    // The Latin letter behind the sign that begins here and how long it is, zero when it is none of these
    std::pair<char, std::size_t> plain_letter(std::string_view text)
    {
        for (const auto &[twin, letter] : kTwins)
        {
            if (text.starts_with(twin))
            {
                return {letter, twin.size()};
            }
        }

        auto byte = [text](std::size_t place) { return place < text.size() ? static_cast<unsigned char>(text[place]) : 0U; };

        // The rows of À to ü, each vowel stands there with all of its marks
        if (byte(0) == 0xC3)
        {
            unsigned sign = byte(1) & 0x1FU;
            char letter = sign < 7 ? 'a' : sign >= 8 && sign < 12 ? 'e' : sign >= 12 && sign < 16 ? 'i' : sign >= 18 && sign < 23 ? 'o' : sign >= 25 && sign < 29 ? 'u' : '\0';

            return {letter, letter == '\0' ? 0U : 2U};
        }

        // Full width letters
        if (byte(0) == 0xEF && (byte(1) == 0xBC || byte(1) == 0xBD))
        {
            unsigned sign = (byte(1) - 0xBCU) * 64 + (byte(2) - 0x80U);
            bool letter = (sign >= 0x21 && sign <= 0x3A) || (sign >= 0x41 && sign <= 0x5A);

            return {letter ? static_cast<char>('a' + (sign - (sign >= 0x41 ? 0x41 : 0x21))) : '\0', letter ? 3U : 0U};
        }

        return {'\0', 0};
    }

    // Small letters, and what looks like a letter is that letter
    std::string as_read(std::string_view text)
    {
        std::string read;

        for (std::size_t place = 0; place < text.size();)
        {
            auto [letter, size] = plain_letter(text.substr(place));
            char sign = size > 0 ? letter : text[place];

            place += std::max<std::size_t>(size, 1);
            sign = sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign + 32) : sign;
            read += sign == '0' ? 'o' : sign == '1' || sign == '!' || sign == '|' ? 'l' : sign == '3' ? 'e' : sign == '4' || sign == '@' ? 'a' : sign == '5' || sign == '$' ? 's' : sign == '7' ? 't' : sign;
        }

        return read;
    }

    // An i and an l are the same stroke in many fonts
    std::string with_one_stroke(std::string text)
    {
        std::ranges::replace(text, 'l', 'i');

        return text;
    }

    // The words of a name as people read them, and all of its letters together
    struct Read
    {
        std::vector<std::string> words;
        std::string together;
    };

    Read read_as(std::string_view text)
    {
        Read read{.words = std::vector<std::string>(1), .together = {}};

        for (char sign : with_one_stroke(as_read(text)))
        {
            if (sign >= 'a' && sign <= 'z')
            {
                read.together += sign;
                read.words.back() += sign;
            }
            else if (!read.words.back().empty())
            {
                read.words.emplace_back();
            }
        }

        std::erase(read.words, "");

        return read;
    }

    template <typename List> bool holds(const List &list, const std::string &word)
    {
        return std::ranges::any_of(list, [&word](std::string_view one) { return with_one_stroke(std::string(one)) == word; });
    }

    bool famous(const Read &read)
    {
        return std::ranges::any_of(kFamous, [&read](std::string_view name) { return read.together.contains(with_one_stroke(std::string(name))); }) || holds(kBrands, read.together);
    }
} // namespace

/**
 * Mails a day of a developer
 */
int ansekai::game_mail::mail_day(const Standing &standing)
{
    if (standing.stopped == "all")
    {
        return 0;
    }

    auto plan = ansekai::auth::find_plan(standing.plan);
    auto before = ansekai::auth::find_plan(standing.approved_on);
    int own = plan ? plan->mail_day : 0;

    // Who asked for more on a large plan and left it would keep what came with it
    bool counts = standing.approved > 0 && plan && (!before || plan->dollars >= before->dollars || plan->id == ansekai::auth::kUnlimited);

    return std::max(own, counts ? standing.approved : 0);
}

/**
 * The part of a day for mails of code
 */
int ansekai::game_mail::texts_a_day(int day)
{
    return static_cast<int>(static_cast<int64_t>(day) * kSharePlayers / 100);
}

/**
 * Is this the address of somebody else
 */
bool ansekai::game_mail::closed_name(std::string_view text)
{
    Read read = read_as(text);

    bool role = std::ranges::any_of(kLongRoles, [&read](std::string_view one)
                                    {
                                        std::string stroke = with_one_stroke(std::string(one));

                                        return read.together.starts_with(stroke) || read.together.ends_with(stroke);
                                    });

    return famous(read) || role || holds(kRoles, read.together) || std::ranges::any_of(read.words, [](const std::string &word) { return holds(kRoles, word) || holds(kBrands, word); });
}

/**
 * Is this the sender of somebody else
 */
bool ansekai::game_mail::closed_sender(std::string_view text)
{
    Read read = read_as(text);

    // Moonfall Support says whose support it is, Support alone could be anybody's
    return famous(read) || (!read.words.empty() && std::ranges::all_of(read.words, [](const std::string &word) { return holds(kRoles, word) || holds(kBrands, word); }));
}

/**
 * Is this an address of our domain
 */
bool ansekai::game_mail::below_ours(std::string_view address)
{
    std::string host(address.substr(std::min(address.find('@') + 1, address.size())));
    std::ranges::transform(host, host.begin(), [](char sign) { return sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign + 32) : sign; });

    return !ses::domain().empty() && (host == ses::domain() || host.ends_with("." + ses::domain()));
}

/**
 * Can this stand before the @
 */
bool ansekai::game_mail::valid_ready_name(std::string_view name)
{
    return name.size() >= 3 && name.size() <= 32 && name.front() != '-' && name.back() != '-' && !name.contains("--") &&
           std::ranges::all_of(name, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '-'; });
}

/**
 * Read a standing
 */
Standing ansekai::game_mail::standing_from(const db::Row &row, std::size_t first)
{
    return {*row[first], std::stoi(*row[first + 1]), *row[first + 2], *row[first + 3]};
}

/**
 * The account that sends for a game
 */
std::optional<Sending> ansekai::game_mail::sending_account(Database &database, const std::string &game_id)
{
    auto rows = database.query(std::string("SELECT a.id, a.address, a.kind, a.is_main, a.tested_at IS NOT NULL AND (a.kind = 'ready' OR a.password <> ''), "
                                           "a.rest_until IS NULL OR a.rest_until < now() + CASE a.kind WHEN 'ready' THEN interval '9 minutes' ELSE interval '10 minutes' END, a.rest_until IS NULL OR a.rest_until < now() + interval '1 minute', "
                                           "(SELECT count(*) FROM game_mail_accounts b WHERE b.game_id = a.game_id AND b.kind = 'own' AND "
                                           "(b.is_main > a.is_main OR (b.is_main = a.is_main AND (b.created_at, b.id) < (a.created_at, a.id)))), "
                                           "COALESCE(a.last_stage IN ('off', 'no_address') AND a.rest_until > now(), false), ") +
                                   kStandingColumns + " FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id WHERE a.game_id = $1 "
                                                      "ORDER BY a.is_main DESC, a.created_at, a.id",
                               {game_id});

    // Nothing goes out from an address of ours while they are turned off. Only the main knows the switch, another server what it was told last
    bool off = site::settings()->role == "main" && !post::open();
    bool some_main = !rows.empty() && *rows.front()[3] == "t";
    bool ours_main = some_main && *rows.front()[2] == "ready";
    std::optional<Sending> resting;

    for (const auto &row : rows)
    {
        bool ready = *row[2] == "ready";
        bool main = *row[3] == "t";

        // Another address of the same game than its main one only helps out when the main one is ours: an own one that rests is the business of its developer.
        // One of ours is no main one while its plan only sends tests, so it does the work of it once the plan has more
        if ((!main && (some_main ? ready || !ours_main : !ready)) || (ready && (off || *row[8] == "t")))
        {
            continue;
        }

        Standing standing = standing_from(row, 9);
        bool works = *row[4] == "t" && *row[5] == "t" && (ready ? mail_day(standing) > 0 : std::stoi(*row[7]) < most_accounts(standing.plan));

        // One of ours that rests for some minutes leaves a code to an own one that works, and gets it when there is none
        if (works && ready && *row[6] != "t")
        {
            resting = Sending{*row[0], *row[1], ready};
        }
        else if (works)
        {
            return Sending{*row[0], *row[1], ready};
        }
    }

    return resting;
}

/**
 * Save an address of ours for a game
 */
std::string ansekai::game_mail::save_ready(Database &database, const std::string &game_id, const ReadyForm &form)
{
    auto name = clean_name(form.sender_name, kMaxSenderName);

    if (!name)
    {
        return "invalid_sender_name";
    }

    if (closed_sender(*name))
    {
        return "sender_name_closed";
    }

    if (!form.reply_to.empty() && !strict_address(form.reply_to))
    {
        return "invalid_reply_to";
    }

    // The main says which address it is, asked again it says the same. So whatever got lost on the way is made up for by pressing once more
    std::string main = main_of(database);
    json asked = {{"game", game_id}, {"name", form.name}, {"replyTo", form.reply_to}};
    json said;

    if (main.empty())
    {
        said = post::take_name(asked, "");
    }
    else
    {
        auto answer = rooms::network::call(main, "/api/network/mail/name", asked, kPatience);

        if (!answer)
        {
            return "main_away";
        }

        said = std::move(*answer);
    }

    auto word = [&said](const char *field) { return said.is_object() && said.contains(field) && said[field].is_string() ? said[field].get<std::string>() : std::string(); };

    if (word("address").empty() || !strict_address(word("address")))
    {
        return word("error").empty() ? "main_away" : word("error");
    }

    db::Transaction transaction(database);
    db::line_up(database, "game mail " + game_id);

    // It has no test of its own, everybody's mails go this way. The first address of a game is its main one, but not while it only sends tests
    auto standing = database.query(std::string("SELECT EXISTS (SELECT 1 FROM game_mail_accounts WHERE game_id = $1 AND is_main), ") + kStandingColumns + " FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1",
                                   {game_id});

    if (standing.empty())
    {
        return "game_not_found";
    }

    bool main_one = *standing.front()[0] == "f" && mail_day(standing_from(standing.front(), 1)) > 0;

    database.query("INSERT INTO game_mail_accounts (id, game_id, address, sender_name, host, port, username, password, per_day, is_main, tested_at, slow_until, kind, reply_to) "
                   "VALUES (gen_random_uuid(), $1, $2, $3, $4, 587, $4, '', $5::int, $6, now(), NULL, 'ready', $7) ON CONFLICT (game_id) WHERE kind = 'ready' "
                   "DO UPDATE SET address = EXCLUDED.address, sender_name = EXCLUDED.sender_name, reply_to = EXCLUDED.reply_to, updated_at = now(), rest_until = NULL, "
                   "texts_rest_until = NULL, last_stage = NULL",
                   {game_id, word("address"), *name, kPlace, kPerDay, main_one ? "t" : "f", form.reply_to});
    transaction.commit();

    return "";
}

/**
 * Ask about the mails of a developer again
 */
void ansekai::game_mail::try_again(Database &database, const std::string &user_id)
{
    database.query("UPDATE game_mail_accounts a SET rest_until = NULL, texts_rest_until = NULL, last_stage = NULL FROM games g WHERE g.id = a.game_id AND g.owner_id = $1 AND a.kind = 'ready' "
                   "AND (a.rest_until IS NOT NULL OR a.texts_rest_until IS NOT NULL)",
                   {user_id});
    database.query("UPDATE game_mails SET next_at = now() WHERE state = 'waiting' AND stage IS NULL AND next_at > now() AND account_id IN "
                   "(SELECT a.id FROM game_mail_accounts a JOIN games g ON g.id = a.game_id WHERE g.owner_id = $1 AND a.kind = 'ready')",
                   {user_id});
}

json ansekai::game_mail::handed_json(const Handed &handed)
{
    return {{"result", handed.result}, {"why", handed.why}, {"seconds", handed.seconds}, {"what", handed.what}};
}

/**
 * Hand a mail to the main
 */
Handed ansekai::game_mail::hand_over(const std::string &main, const json &mail)
{
    constexpr auto kResults = std::to_array<std::string_view>({"sent", "refused", "later", "unsure"});
    json said;

    if (main.empty())
    {
        try
        {
            return post::send(mail, "");
        }
        catch (const std::exception &error)
        {
            std::cerr << "a mail of a game waits: " << std::string_view(error.what()).substr(0, 200) << std::endl;
            return {"later", "main_away", 20, "all"};
        }
    }

    if (mail.dump(-1, ' ', false, json::error_handler_t::replace).size() > kMaxBody)
    {
        return {"refused", "mail_too_large"};
    }

    auto answer = rooms::network::call(main, "/api/network/mail/send", mail, kPatience);

    // Whatever became of it: the main knows the mail by its token and says so when it is asked again
    if (!answer)
    {
        return {"later", "main_away", 20, "all"};
    }

    said = std::move(*answer);

    auto text = [&said](const char *field) { return said.is_object() && said.contains(field) && said[field].is_string() ? said[field].get<std::string>() : std::string(); };

    if (!std::ranges::contains(kResults, std::string_view(text("result"))))
    {
        return {"later", "main_away", 20, "all"};
    }

    int seconds = said.contains("seconds") && said["seconds"].is_number_integer() ? static_cast<int>(std::clamp<int64_t>(said["seconds"].get<int64_t>(), 0, 86400)) : 0;
    std::string what = text("what");

    return {text("result"), text("why").substr(0, 40), seconds, what == "texts" || what == "all" ? what : "mail"};
}

/**
 * The name of the main
 */
std::string ansekai::game_mail::main_of(Database &database)
{
    if (site::settings()->role != "node")
    {
        return "";
    }

    auto rows = database.query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1");

    return rows.empty() ? "unknown" : *rows.front()[0];
}
