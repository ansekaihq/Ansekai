#include "ansekai/game_mail/order.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/choices.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/game_mail/templates.hpp"
#include "ansekai/usage/spend.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Order;
using ansekai::game_mail::Placed;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kPlayerADay = 10;
constexpr int kWaitingSolo = 1000; // Of a customer, with all games
constexpr int kWaiting = 10000;
constexpr std::size_t kMaxKey = 100;
constexpr int kLifeDays = 3;
constexpr const char *kLife = "3 days"; // A gift that comes later than this is a riddle, and a provider that is away for so long isn't coming back by itself

namespace
{
    Placed refuse(const char *word, std::string_view detail = {})
    {
        // What code typed goes into its own logs, in a form that can't be anything else there
        return {.done = false, .word = word, .detail = ansekai::game_mail::clean_line(detail.substr(0, 200), 200).value_or("")};
    }
} // namespace

/**
 * Put a mail in line
 */
Placed ansekai::game_mail::place(Database &database, const std::string &game_id, const Order &order)
{
    if (!order.key.empty() && (order.key.size() > kMaxKey * 4 || clean_line(order.key, kMaxKey) != order.key))
    {
        return refuse("invalid_key");
    }

    std::string from = order.from.substr(0, 255);
    std::ranges::transform(from, from.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

    // What is no address asks nobody: a text cut in the middle of a letter would break the transaction of the code
    if (!from.empty() && !strict_address(from))
    {
        return refuse("unknown_sender", order.from);
    }

    // Without a name it is the main address, or the one that helps out while an address of ours only sends tests
    auto sending = from.empty() ? sending_account(database, game_id) : std::nullopt;

    auto accounts = database.query(std::string("SELECT a.id, a.tested_at IS NOT NULL AND (a.kind = 'ready' OR a.password <> ''), u.plan, (SELECT count(*) FROM game_mail_accounts b WHERE b.game_id = a.game_id AND b.kind = 'own' AND "
                                   "(b.is_main > a.is_main OR (b.is_main = a.is_main AND (b.created_at, b.id) < (a.created_at, a.id)))), a.address, a.kind, ") + kStandingColumns +
                                       " FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id "
                                       "WHERE a.game_id = $1 AND CASE WHEN $3 <> '' THEN a.id::text = $3 WHEN $2 = '' THEN a.is_main ELSE a.address = $2 END",
                                   {game_id, from, sending ? sending->id : ""});

    // An address that isn't connected is a slip in the code, one without any account is a game that has no mail yet
    if (accounts.empty())
    {
        return from.empty() ? refuse("mail_off") : refuse("unknown_sender", order.from);
    }

    const auto &account = accounts.front();

    bool ready = *account[5] == "ready";
    int day = ready ? mail_day(standing_from(account, 6)) : 0;

    // An address of ours says why, only its developer can do something about it
    if (ready && (day == 0 || !account[9]->empty()))
    {
        Placed refusal = refuse("mail_off");

        refusal.reason = !account[9]->empty() ? "the mails of your Ansekai address are stopped, look at Mail of the settings" : "the Ansekai address of this plan only sends tests, look at Mail of the settings";

        return refusal;
    }

    if (*account[1] != "t" || (!ready && std::stoi(*account[3]) >= most_accounts(*account[2])))
    {
        return refuse("mail_off", order.from);
    }

    // Each of its mails costs a little, like everything else that stops there
    if (ready && ansekai::usage::over_limit(game_id))
    {
        return refuse("over_limit");
    }

    auto found = template_by_name(database, game_id, order.template_name);

    if (!found)
    {
        return refuse("unknown_template", order.template_name);
    }

    // The template says what happens with a language it doesn't have
    auto language = pick_language(found->content, order.language);

    if (!language)
    {
        Placed refusal = refuse("no_language", order.language);

        refusal.quiet = !found->content.warns;

        return refusal;
    }

    std::string wrong;
    std::string name;
    auto values = read_values(found->content, order.params, wrong, name);

    if (!values)
    {
        return refuse(wrong.c_str(), name);
    }

    // Written once to see that it can be: the same value in many places of a template grows
    try
    {
        write_template(found->content, *language, *values, {}, {});
    }
    catch (const TooLarge &)
    {
        return refuse("mail_too_large");
    }

    auto players = core::is_uuid(order.player) ? database.query("SELECT COALESCE(email, ''), email_verified_at IS NOT NULL, email_sure_at IS NOT NULL FROM players WHERE id = $1 AND game_id = $2", {order.player, game_id}) : db::Rows{};

    if (players.empty())
    {
        return refuse("player_not_found");
    }

    const std::string &email = *players.front()[0];

    if (email.empty() || !strict_address(email))
    {
        return refuse("no_email");
    }

    // Anybody can register the address of anybody. Only who has the mailbox gets more than a code there
    if (*players.front()[1] != "t")
    {
        return refuse("not_verified");
    }

    // The code of that proof went over the mail server of the developer. Below our domain nobody but the player may have read it
    if (ready && *players.front()[2] != "t")
    {
        Placed refusal = refuse("not_verified");

        refusal.reason = "the player proved the email over your own mail account, an address from Ansekai needs a code that came from it. Let the player verify once more";

        return refusal;
    }

    // The player said so below an earlier mail. Code hears it, a game can show the same thing in the game then
    if (refused(database, order.player, found->id, found->name, *account[4]))
    {
        return refuse("opted_out");
    }

    // Before the limits: code that asks again with the key of a mail that went out hears so, however many there were since
    if (!order.key.empty() && !database.query("SELECT 1 FROM game_mails WHERE player_id = $1 AND dedupe_key = $2 AND state <> 'failed'", {order.player, order.key}).empty())
    {
        return {.done = true, .word = "already_sent", .detail = ""};
    }

    if (std::stoi(*database.query("SELECT count(*) FROM game_mails WHERE player_id = $1 AND type = 'custom' AND created_at > now() - interval '1 day'", {order.player}).front()[0]) >= kPlayerADay)
    {
        return refuse("too_many");
    }

    auto plan = ansekai::auth::find_plan(*account[2]); // A server without limits gives everybody its own plan
    int most = plan && plan->id == "solo" ? kWaitingSolo : kWaiting;

    // A mail nobody can send within its life would only be told as sent. An address of ours has a known day, for all games of the developer
    if (ready)
    {
        most = std::min(kWaiting, texts_a_day(day) * kLifeDays);
    }

    auto waiting = database.query("SELECT count(*) FROM (SELECT 1 FROM game_mails m WHERE m.account_id IN (SELECT a.id FROM game_mail_accounts a JOIN games g ON g.id = a.game_id "
                                  "WHERE g.owner_id = (SELECT owner_id FROM games WHERE id = $1) AND a.kind = $3) AND m.state = 'waiting' LIMIT $2::int) w",
                                  {game_id, std::to_string(most), ready ? "ready" : "own"});

    if (std::stoi(*waiting.front()[0]) >= most)
    {
        Placed refusal = refuse("queue_full");

        if (ready)
        {
            refusal.reason = "your Ansekai addresses send " + std::to_string(texts_a_day(day)) + " mails of code a day and " + std::to_string(most) + " wait already, ask for more in Mail of the settings";
        }

        return refusal;
    }

    // Held until this is saved: an address that is taken out at this moment either has the mail or refuses it
    if (database.query("SELECT 1 FROM game_mail_accounts WHERE id = $1 FOR KEY SHARE", {account[0]}).empty())
    {
        return from.empty() ? refuse("mail_off") : refuse("unknown_sender", order.from);
    }

    auto rows = database.query("INSERT INTO game_mails (game_id, account_id, player_id, type, priority, proven, dedupe_key, token, template_id, template_version, params, expires_at, locale) "
                               "VALUES ($1, $2, $3, 'custom', 1, true, NULLIF($4, ''), $5, $6, $7::int, $8::jsonb, now() + $9::interval, $10) "
                               "ON CONFLICT (player_id, dedupe_key) WHERE dedupe_key IS NOT NULL AND state <> 'failed' DO NOTHING RETURNING 1",
                               {game_id, *account[0], order.player, order.key, ansekai::auth::random_token(16), found->id, std::to_string(found->version), json(*values).dump(), kLife, *language});

    return {.done = true, .word = rows.empty() ? "already_sent" : "", .detail = ""};
}

/**
 * What the logs of a game say
 */
std::string ansekai::game_mail::log_line(const Placed &placed)
{
    // A player who wants no mails is no mistake of the code
    if (placed.done || placed.quiet || placed.word == "opted_out")
    {
        return "";
    }

    auto because = [&placed]() -> std::string
    {
        if (!placed.reason.empty())
        {
            return placed.reason;
        }

        if (placed.word == "unknown_sender")
        {
            return "\"" + placed.detail + "\" isn't connected to this game, look at Mail in its settings";
        }

        if (placed.word == "unknown_template")
        {
            return "there is no template \"" + placed.detail + "\"";
        }

        if (placed.word == "no_language")
        {
            return "its template has no language \"" + placed.detail + "\", and its settings say to send none then";
        }

        if (placed.word == "missing_param" || placed.word == "bad_param")
        {
            return "the parameter \"" + placed.detail + "\" is " + (placed.word == "missing_param" ? "missing" : "too long or not a text");
        }

        return placed.word == "mail_off"           ? "no mail account of this game can send now, connect one and send a test in Mail of its settings"
               : placed.word == "no_email"         ? "the player has no email"
               : placed.word == "not_verified"     ? "the player never proved the email"
               : placed.word == "player_not_found" ? "there is no such player"
               : placed.word == "too_many"         ? "the player got ten mails today"
               : placed.word == "queue_full"       ? "too many mails wait already"
               : placed.word == "over_limit"       ? "the use of this month reached the limit you set"
               : placed.word == "mail_too_large"   ? "it is too large with these parameters in it"
                                                   : "the key is too long or not a text";
    }();

    return std::string(placed.word == "no_language" ? "warning: " : "") + "mail not sent: " + because + " (" + placed.word + ")";
}
