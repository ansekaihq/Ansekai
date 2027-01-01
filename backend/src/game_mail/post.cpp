#include "ansekai/game_mail/post.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/letter.hpp"
#include "ansekai/game_mail/ses.hpp"
#include "ansekai/game_mail/testers.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/mail/mail.hpp"
#include "ansekai/network/homes.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Handed;
using ansekai::game_mail::Letter;
using ansekai::game_mail::Standing;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;
namespace ses = ansekai::game_mail::ses;

/**
 * Constants
 */
constexpr ansekai::db::Limits kPatience{.statement = std::chrono::seconds(5), .lock = std::chrono::seconds(1)}; // Whoever waits for this waits for a thread of the main
constexpr std::chrono::seconds kTooLate(2);        // Since the call came. The other side has given up before Amazon would be through then
constexpr int kMembersAtOnce = 3;                  // The servers share few threads here, their rooms need them too
constexpr int kMemberTextsAtOnce = 2;
constexpr int kTestsADay = 100;                    // Of a developer
constexpr int kTestsATester = 5;
constexpr int kUnprovenShare = 90;                 // Of a day in percent: codes to addresses nobody proved stop here, the rest is for players with a proven one
constexpr int kUnprovenAMinute = 30;               // Of a developer
constexpr int kUnprovenAMailbox = 10;              // A day over all games, then one an hour
constexpr int kStillSending = 15;                  // Seconds. Nobody works on a mail for longer
constexpr int kAwayInARow = 3;
constexpr int kDayOfSmall = 1000;                  // Whoever sent less goes on when half of the total is used
constexpr double kTextsHalf = 0.5;                 // Of what Amazon takes from us in a day
constexpr double kTextsEnd = 0.8;
constexpr double kUnprovenEnd = 0.9;
constexpr double kCodesEnd = 0.98;
constexpr double kPace = 0.9;                      // Of the mails a second Amazon takes
constexpr int kStopBounces = 10;                   // In a week, of a developer: this many and this part in thousandths
constexpr int kStopBouncesShare = 50;
constexpr int kStopComplaints = 3;
constexpr int kStopComplaintsShare = 1;
constexpr int kBrakeBounces = 20;                  // In a day, of everybody
constexpr int kBrakeUnproven = 3;                  // In percent
constexpr int kBrakeTexts = 5;
constexpr int kBlockedDays = 14;
constexpr int kReturnedDays = 3;
constexpr int kKeptDays = 30;
constexpr int kRestDays = 90;                      // Of the name of a deleted game
constexpr std::chrono::minutes kVerdict(2);        // How long a look at a tenant counts
constexpr std::chrono::hours kStale(26);           // Without a good check
constexpr std::chrono::hours kDeaf(1);             // Without an answer of the queue
constexpr const char *kStrangers = "strangers";    // Sends the codes to unproven addresses of all games
constexpr const char *kChecks = "checks";          // Sends the two mails of a check
constexpr std::size_t kMaxPicture = 100;

namespace
{
    // How a tenant stood when somebody looked last
    struct Verdict
    {
        std::string status;
        Clock::time_point at;
    };

    // Everything that is known without the database. A restart forgets it and looks again
    struct Desk
    {
        std::mutex mutex;
        std::condition_variable quiet; // No mail is on its way any more
        bool read = false;             // Somebody looked at the switch since the start
        bool open = false;             // The switch of the admin, with a check that belongs to the settings of now
        std::optional<Clock::time_point> checked; // The last good check
        bool strangers = false;                   // Their tenant is there

        std::optional<ses::Account> account;
        Clock::time_point looked{};    // When the account said that
        std::string trouble;           // Of our account or our domain, empty when all is well
        std::string domain_trouble;    // What the last answer said
        bool look_now = false;         // A mail was refused, how does the account stand
        int unanswered = 0;            // Questions about the account in a row
        double handed = 0;             // Mails since the look
        Clock::time_point full_until{};
        Clock::time_point heard = Clock::now(); // The queue answered

        bool strangers_off = false;    // Amazon stopped their tenant
        bool hold_unproven = false;    // Too many bounces of everybody together
        bool hold_texts = false;

        int in_a_row = 0;              // Mails that Amazon didn't answer
        Clock::time_point away_until{};
        bool trying = false;           // One mail finds out whether it is back
        double tokens = 0;             // Mails of this second
        Clock::time_point filled{};

        int inside = 0;
        int members = 0;
        int member_texts = 0;
        bool closing = false;

        std::map<std::string, Verdict> verdicts;
        std::deque<std::string> look_at;  // Tenants somebody wants to know about
        std::deque<std::string> make;     // Developers without a tenant
        std::map<std::string, Clock::time_point> made; // Tries of the last hour
        bool check = false;               // The admin wants one
        std::vector<std::pair<std::string, std::string>> unsaved; // Mails that went out while the database was away, with what Amazon calls them
    } desk;

    Handed later(int seconds, const char *why, const char *what = "mail")
    {
        return {"later", why, seconds, what};
    }

    Handed refused(const char *why)
    {
        return {"refused", why};
    }

    std::string text_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string tenant_of(const std::string &user_id)
    {
        return "u-" + user_id;
    }

    std::string_view reason(const std::exception &error)
    {
        std::string_view text = error.what();

        return text.substr(0, text.find('\n'));
    }

    std::optional<std::string> from_base64(const std::string &text)
    {
        if (text.size() % 4 != 0)
        {
            return std::nullopt;
        }

        std::string bytes(3 * (text.size() / 4), '\0');
        int written = EVP_DecodeBlock(reinterpret_cast<unsigned char *>(bytes.data()), reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));

        if (written < 0)
        {
            return std::nullopt;
        }

        std::size_t filled = text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0;

        bytes.resize(static_cast<std::size_t>(written) - filled);

        return bytes;
    }

    // Counts the calls that are past the door, and leaves with the scope
    class Door
    {
    public:
        // The end of the server waits for whoever is inside, until its mail is written down
        Door(bool member, bool code) : member_(member), text_(member && !code)
        {
            std::scoped_lock lock(desk.mutex);

            closing_ = desk.closing;
            inside_ = !closing_ && (!member_ || (desk.members < kMembersAtOnce && (!text_ || desk.member_texts < kMemberTextsAtOnce)));

            if (inside_)
            {
                desk.inside++;
                desk.members += member_ ? 1 : 0;
                desk.member_texts += text_ ? 1 : 0;
            }
        }

        ~Door()
        {
            if (inside_)
            {
                std::scoped_lock lock(desk.mutex);

                desk.inside--;
                desk.members -= member_ ? 1 : 0;
                desk.member_texts -= text_ ? 1 : 0;
                desk.quiet.notify_all();
            }
        }

        Door(const Door &) = delete;
        Door &operator=(const Door &) = delete;

        bool inside() const
        {
            return inside_;
        }

        bool closing() const
        {
            return closing_;
        }

    private:
        bool member_;
        bool text_;
        bool inside_ = false;
        bool closing_ = false;
    };

    // The mail that a call describes, with nothing in it but what this server knows how to check
    struct Wish
    {
        std::string game;
        std::string token;
        std::string kind;
        bool proven = false;
        Letter letter;
        std::string unsubscribe;
        std::string reply_to;
    };

    std::optional<Wish> wish_from(const json &body, const std::string &member)
    {
        Wish wish{.game = text_in(body, "game"), .token = text_in(body, "token"), .kind = text_in(body, "kind"), .proven = body.is_object() && body.contains("proven") && body["proven"] == json(true),
                  .letter = {}, .unsubscribe = text_in(body, "unsubscribe"), .reply_to = text_in(body, "replyTo")};
        bool token = !wish.token.empty() && wish.token.size() <= 64 && std::ranges::all_of(wish.token, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9'); });

        if (!ansekai::core::is_uuid(wish.game) || !token || (wish.kind != "text" && wish.kind != "code" && wish.kind != "test"))
        {
            return std::nullopt;
        }

        wish.letter.to = text_in(body, "to");
        wish.letter.sender_name = text_in(body, "senderName");
        wish.letter.subject = text_in(body, "subject");
        wish.letter.text = text_in(body, "text");
        wish.letter.html = text_in(body, "html");
        wish.letter.token = wish.token;

        if (auto pictures = body.find("pictures"); pictures != body.end() && pictures->is_array())
        {
            for (const json &picture : *pictures)
            {
                std::string id = text_in(picture, "id");
                auto data = from_base64(text_in(picture, "data"));
                bool plain = !id.empty() && id.size() <= kMaxPicture &&
                             std::ranges::all_of(id, [](unsigned char sign) { return std::isalnum(sign) != 0 || sign == '-' || sign == '_' || sign == '.'; });

                if (!plain || !data)
                {
                    return std::nullopt;
                }

                wish.letter.pictures.emplace_back(id, std::move(*data));
            }
        }

        // The page of the choices lives on the home of the game. On this server the site stands in front of it, under its own address
        if (!wish.unsubscribe.empty() && !member.empty())
        {
            std::string page = ansekai::network::url_of(member) + "/api/mail/choices?t=";
            bool own = wish.unsubscribe.starts_with(page) && wish.unsubscribe.size() < 1000 &&
                       std::ranges::all_of(wish.unsubscribe.substr(page.size()), [](unsigned char sign) { return std::isalnum(sign) != 0 || std::string_view("-_.=%").contains(static_cast<char>(sign)); });

            wish.unsubscribe = own ? wish.unsubscribe : "";
        }

        return wish;
    }

    void ask_for_look(const std::string &tenant)
    {
        if (!std::ranges::contains(desk.look_at, tenant))
        {
            desk.look_at.push_back(tenant);
        }
    }

    void ask_for_tenant(const std::string &tenant)
    {
        auto tried = desk.made.find(tenant);

        // Something is wrong with it, asking all the time would keep the others waiting
        if (tried != desk.made.end() && Clock::now() - tried->second < (ses::faked() ? std::chrono::seconds(1) : std::chrono::hours(1)))
        {
            return;
        }

        if (!std::ranges::contains(desk.make, tenant))
        {
            desk.make.push_back(tenant);
        }
    }

    // What holds back mails of everybody, apart from the one who sends. The mail of a small developer goes on while there is room
    std::optional<Handed> held_back(const Wish &wish, int texts_of_owner)
    {
        std::scoped_lock lock(desk.mutex);
        auto now = Clock::now();
        bool text = wish.kind != "code";
        bool stranger = wish.kind == "code" && !wish.proven;

        // It never heard of our account since the start
        if (!desk.account)
        {
            return later(5, "starting", "all");
        }

        if (!desk.trouble.empty())
        {
            return later(300, "our_trouble", "all");
        }

        // Without a check that came back nobody hears of bounces, the codes have to go all the same
        if (text && ((!desk.checked || now - *desk.checked > kStale) || now - desk.heard > kDeaf))
        {
            return later(600, "unchecked", "texts");
        }

        if ((stranger && (desk.hold_unproven || desk.strangers_off)) || (text && desk.hold_texts))
        {
            return later(600, "held", text ? "texts" : "mail");
        }

        double most = desk.account->most_a_day;
        double sent = desk.account->sent + desk.handed;
        bool old = now - desk.looked > std::chrono::hours(1);

        if (now < desk.full_until || (text && old) ||
            (most >= 0 && ((text && sent >= most * kTextsEnd) || (wish.kind == "text" && sent >= most * kTextsHalf && texts_of_owner >= kDayOfSmall) || (stranger && sent >= most * kUnprovenEnd) ||
                           sent >= most * kCodesEnd)))
        {
            return later(600, "total_full", text ? "texts" : stranger ? "mail" : "all");
        }

        return std::nullopt;
    }

    // The last question before a mail goes: is Amazon there, and is there room in this second. A yes takes that room
    std::optional<Handed> no_room(const Wish &wish)
    {
        std::scoped_lock lock(desk.mutex);
        auto now = Clock::now();
        bool text = wish.kind != "code";

        if (now < desk.away_until || (desk.trying && desk.in_a_row >= kAwayInARow))
        {
            return later(now < desk.away_until ? static_cast<int>(std::chrono::ceil<std::chrono::seconds>(desk.away_until - now).count()) : 5, "amazon_away", "all");
        }

        // As many in a second as it takes, and the last third of them for codes
        double pace = std::max((desk.account ? desk.account->most_a_second : 1.0) * kPace, 1.0);

        desk.tokens = std::min(pace, desk.tokens + std::chrono::duration<double>(now - desk.filled).count() * pace);
        desk.filled = now;

        if (desk.tokens < (text ? std::max(1.0, pace / 3) : 1.0))
        {
            return later(text ? 3 : 1, "pace");
        }

        desk.tokens -= 1;
        desk.trying = desk.in_a_row >= kAwayInARow;

        return std::nullopt;
    }

    // Everything the main knows about a game and its developer
    struct Owner
    {
        std::string id;
        std::string email;
        Standing standing;
        std::string address;
        std::string stopped_why;
        bool tenant = false;
    };

    // What the row of a mail says about another try, or the row itself
    struct Taken
    {
        std::optional<Handed> answer;
        std::string id;
        std::string tries;
        bool looked = false; // It was refused before, and somebody looked at its tenant since
    };

    Taken take(Database &database, const Wish &wish, const Owner &owner, const std::string &to_key, Clock::time_point came)
    {
        ansekai::db::Transaction transaction(database, kPatience);

        // Everything of one developer in a line, whichever server it comes from: only so the limits hold and one token goes out once
        ansekai::db::line_up(database, "ready mail " + owner.id);

        auto known = database.query("SELECT state, why, tries, sending_at < now() - make_interval(secs => $3::int) FROM ready_mails WHERE game_id = $1 AND token = $2",
                                    {wish.game, wish.token, std::to_string(kStillSending)});

        bool looked = !known.empty() && *known.front()[1] == "looking";

        if (!known.empty())
        {
            const std::string &state = *known.front()[0];
            bool once_more = wish.kind == "code" && std::stoi(*known.front()[2]) < 2;

            if (state == "sent" || state == "refused")
            {
                return {Handed{state, *known.front()[1]}, "", ""};
            }

            if (state == "sending" && known.front()[3].value_or("f") != "t")
            {
                return {later(5, "sending"), "", ""};
            }

            // Somebody waits for a code, and the same one twice does no harm. Anything else that may have arrived never goes again
            if ((state == "sending" || state == "unsure") && !once_more)
            {
                database.query("UPDATE ready_mails SET state = 'unsure' WHERE game_id = $1 AND token = $2", {wish.game, wish.token});
                transaction.commit();

                return {Handed{"unsure", "no_answer"}, "", ""};
            }
        }

        auto blocked = database.query("SELECT reason FROM ready_blocked WHERE to_key = $1 AND (until IS NULL OR until > now()) AND (reason = 'bounced' OR (owner_id = $2 AND "
                                      "((reason = 'complained' AND $3 = 'text') OR (reason = 'returned' AND $3 <> 'code')))) LIMIT 1",
                                      {to_key, owner.id, wish.kind});

        if (!blocked.empty())
        {
            return {refused(*blocked.front()[0] == "bounced" ? "bounced" : *blocked.front()[0] == "returned" ? "returned" : "complained"), "", ""};
        }

        auto counts = database.query("SELECT count(*) FILTER (WHERE kind IN ('text', 'code')), count(*) FILTER (WHERE kind = 'test'), count(*) FILTER (WHERE kind = 'test' AND to_key = $2), "
                                     "count(*) FILTER (WHERE kind = 'code' AND NOT proven AND sending_at > now() - interval '1 minute'), "
                                     "COALESCE(ceil(extract(epoch FROM min(sending_at) FILTER (WHERE (kind = 'test') = ($3 = 'test')) + interval '1 day' - now())), 0)::int FROM ready_mails "
                                     "WHERE owner_id = $1 AND state IN ('sending', 'sent', 'unsure') AND sending_at > now() - interval '1 day' AND NOT (game_id = $4 AND token = $5)",
                                     {owner.id, to_key, wish.kind, wish.game, wish.token})
                          .front();
        auto count = [&counts](std::size_t index) { return std::stoll(*counts[index]); };
        int free_in = std::clamp(std::stoi(*counts[4]), 60, 3600);
        int64_t day = ansekai::game_mail::mail_day(owner.standing);

        if (wish.kind == "test")
        {
            if (count(1) >= kTestsADay || count(2) >= kTestsATester)
            {
                return {later(free_in, count(1) >= kTestsADay ? "tests_full" : "tester_full"), "", ""};
            }
        }
        else if (wish.kind == "text" ? count(0) >= ansekai::game_mail::texts_a_day(static_cast<int>(day)) : count(0) * 100 >= day * (wish.proven ? 100 : kUnprovenShare))
        {
            return {later(free_in, "day_full", wish.kind == "text" ? "texts" : "mail"), "", ""};
        }

        // Half of the total is gone: whoever has sent a lot already waits, everybody else goes on
        if (auto held = held_back(wish, static_cast<int>(count(0))))
        {
            return {*held, "", ""};
        }

        if (wish.kind == "code" && !wish.proven)
        {
            if (count(3) >= kUnprovenAMinute)
            {
                return {later(10, "pace"), "", ""};
            }

            // One mailbox over all games: whoever types the address of somebody else into a hundred of them reaches it no more often than with one
            auto box = database.query("SELECT count(*), COALESCE(max(sending_at) > now() - interval '1 hour', false) FROM ready_mails WHERE to_key = $1 AND kind = 'code' AND NOT proven "
                                      "AND state IN ('sending', 'sent', 'unsure') AND sending_at > now() - interval '1 day' AND NOT (game_id = $2 AND token = $3)",
                                      {to_key, wish.game, wish.token})
                           .front();

            if (std::stoi(*box[0]) >= kUnprovenAMailbox && *box[1] == "t")
            {
                return {refused("too_many"), "", ""};
            }

            // The brake of one developer. It only holds these: a stranger makes them bounce, and the players with a proven address have done nothing
            auto bounces = database.query("SELECT count(*) FILTER (WHERE bounced_at IS NOT NULL), count(*) FROM ready_mails WHERE owner_id = $1 AND kind = 'code' AND NOT proven AND state = 'sent' "
                                          "AND sending_at > now() - interval '1 day'",
                                          {owner.id})
                               .front();

            if (std::stoll(*bounces[0]) >= kStopBounces && std::stoll(*bounces[0]) * 10 >= std::stoll(*bounces[1]))
            {
                return {later(600, "held"), "", ""};
            }
        }

        // The other server stopped waiting long ago, its next call finds the mail as it was
        if (Clock::now() - came > kTooLate)
        {
            return {later(2, "slow"), "", ""};
        }

        if (auto full = no_room(wish))
        {
            return {*full, "", ""};
        }

        auto row = database.query("INSERT INTO ready_mails (owner_id, game_id, token, kind, proven, to_key, tagged, state, sending_at) VALUES ($1, $2, $3, $4, $5, $6, $7, 'sending', now()) "
                                  "ON CONFLICT (game_id, token) DO UPDATE SET state = 'sending', why = '', sending_at = now(), tries = ready_mails.tries + (ready_mails.state IN ('sending', 'unsure'))::int "
                                  "RETURNING id, tries",
                                  {owner.id, wish.game, wish.token, wish.kind, wish.proven ? "t" : "f", to_key, wish.letter.to.contains('+') ? "t" : "f"})
                       .front();

        if (wish.kind != "test")
        {
            database.query("UPDATE ready_names SET used = true WHERE game_id = $1 AND released_at IS NULL AND NOT used", {wish.game});
        }

        transaction.commit();

        return {std::nullopt, *row[0], *row[1], looked};
    }

    // Write down how a try went, only this try: a later one may be on its way already
    bool write(Database &database, const std::string &id, const std::string &tries, const Handed &handed, const std::string &message_id)
    {
        try
        {
            database.query("UPDATE ready_mails SET state = $3, why = $4, message_id = $5, sending_at = CASE WHEN $3 IN ('later', 'refused') THEN NULL ELSE sending_at END WHERE id = $1::bigint AND tries = $2::int",
                           {id, tries, handed.result, handed.why, message_id});
            return true;
        }
        catch (const ansekai::db::DatabaseError &error)
        {
            std::cerr << "a mail that is " << handed.result << " couldn't be written down: " << reason(error) << std::endl;
            return false;
        }
    }

    // What the answer of Amazon means for this mail and for all others
    Handed judged(const ses::Answer &answer, const Wish &wish, const std::string &tenant, bool looked)
    {
        std::scoped_lock lock(desk.mutex);
        auto now = Clock::now();
        bool text = wish.kind != "code";

        // Three in a row that nobody answered: the next ones would only wait for it too
        if (answer.result == ses::Result::Away || answer.result == ses::Result::Unsure)
        {
            desk.in_a_row++;
            desk.trying = false;

            if (desk.in_a_row >= kAwayInARow)
            {
                desk.away_until = now + (ses::faked() ? std::chrono::seconds(2) : std::chrono::seconds(30));
            }

            return answer.result == ses::Result::Unsure ? Handed{"unsure", "no_answer"} : later(20, "amazon_away");
        }

        desk.in_a_row = 0;
        desk.trying = false;

        switch (answer.result)
        {
        case ses::Result::Sent:
            desk.handed++;
            return {"sent", ""};
        case ses::Result::Busy:
            desk.tokens = 0;
            return later(2, "pace");
        case ses::Result::Crowded:
            return later(text ? 300 : 30, "pace");
        case ses::Result::Full:
            desk.full_until = now + std::chrono::minutes(5);
            return later(600, "total_full", text ? "texts" : "all");
        case ses::Result::Tenant:
            std::cerr << "Amazon doesn't send for the tenant " << tenant << ": " << answer.words << std::endl;
            desk.strangers = desk.strangers && tenant != kStrangers;
            ask_for_tenant(tenant);
            ask_for_look(tenant); // It may be there and stopped, the words of Amazon don't tell
            return later(ses::faked() ? 1 : 60, "tenant");
        default:
            break;
        }

        // It took none of it and the name of its error proves little. When the tenant and our account are fine it can only be the mail. That they were fine before
        // the first refusal says nothing: Amazon stops a tenant between two mails
        auto verdict = desk.verdicts.find(tenant);

        if (!looked || verdict == desk.verdicts.end() || now - verdict->second.at > kVerdict)
        {
            ask_for_look(tenant);
            return later(ses::faked() ? 1 : 5, "looking");
        }

        if (verdict->second.status == "DISABLED")
        {
            return tenant == kStrangers ? later(600, "held") : later(3600, "stopped", text ? "texts" : "mail");
        }

        if (!desk.trouble.empty())
        {
            return later(300, "our_trouble", "all");
        }

        // Our account or the domain may have stopped a moment ago, the last look says nothing about now
        if (now - desk.looked > kVerdict)
        {
            desk.look_now = true;
            return later(ses::faked() ? 1 : 5, "looking");
        }

        std::cerr << "Amazon refused a mail of game " << wish.game << ": " << answer.words << std::endl;

        return refused("text");
    }

    // How the switch stands, and whether the check behind it is one of these settings
    void read_switch(Database &database)
    {
        auto row = database.query("SELECT ready_mail, ready_mail_checked_for = $1, COALESCE(extract(epoch FROM now() - ready_mail_checked_at), 1e9)::bigint, ready_mail_strangers_at IS NOT NULL FROM site_settings",
                                  {ses::fingerprint()});

        std::scoped_lock lock(desk.mutex);

        if (row.empty())
        {
            return;
        }

        auto age = std::chrono::seconds(std::stoll(*row.front()[2]));

        desk.checked = *row.front()[1] == "t" && age < std::chrono::hours(24 * 365) ? std::optional(Clock::now() - age) : std::nullopt;
        desk.read = true;
        desk.open = *row.front()[0] == "t" && desk.checked && ses::configured();
        desk.strangers = *row.front()[3] == "t";
    }

    // Our account and our domain at Amazon. When it doesn't answer the last numbers count on for a while
    void look_at_account()
    {
        std::string words;
        auto account = ses::account(words);

        if (!account)
        {
            std::cerr << "Amazon doesn't tell how the account stands: " << words << std::endl;

            // Once is nothing. With a key it doesn't take every mail would be refused, and nobody would hear why
            std::string trouble = "Amazon doesn't tell how the account stands: " + words;
            bool lasting = [] { std::scoped_lock lock(desk.mutex); return ++desk.unanswered >= kAwayInARow; }();

            if (lasting)
            {
                std::scoped_lock lock(desk.mutex);

                desk.trouble = trouble;
            }

            if (lasting)
            {
                ansekai::site::alerts::raise("ready mail", "Mails of games over Amazon wait", trouble);
            }

            return;
        }

        std::this_thread::sleep_for(ses::faked() ? std::chrono::milliseconds(1) : std::chrono::milliseconds(1100));

        std::string trouble = account->standing == "SHUTDOWN" ? "Amazon stopped the account" : !account->sends ? "the account may not send" : "";

        auto domain = ses::domain_trouble();
        double most = account->most_a_day;
        bool half = most > 0 && account->sent >= most / 2;

        {
            std::scoped_lock lock(desk.mutex);

            desk.account = account;
            desk.looked = Clock::now();
            desk.handed = 0;
            desk.domain_trouble = domain.value_or(desk.domain_trouble); // One question without an answer says nothing about the domain
            trouble = trouble.empty() ? desk.domain_trouble : trouble;
            desk.trouble = trouble;
            desk.unanswered = 0;
        }

        auto say = [](bool holds, const char *key, const char *title, const std::string &detail)
        {
            holds ? ansekai::site::alerts::raise(key, title, detail) : ansekai::site::alerts::clear(key);
        };

        bool review = !account->healthy && trouble.empty();

        say(!trouble.empty(), "ready mail", "Mails of games over Amazon wait", trouble);
        say(review, "ready mail review", "Amazon looks at our mail account", "Its standing is " + account->standing + ", look at bounces and complaints on the page Mail");
        say(half, "ready mail half", "Half of the mails of a day are used", std::format("{:.0f} of {:.0f}. Ask Amazon for more in Service Quotas, it takes about a day", account->sent, most));
    }

    // What a look at a tenant means: Amazon stops a developer by itself when too many mails come back
    void look_at_tenant(Database &database, const std::string &name)
    {
        std::string words;
        auto tenant = ses::tenant(name, words);

        if (!tenant)
        {
            std::cerr << "Amazon doesn't tell how the tenant " << name << " stands: " << words << std::endl;
            return;
        }

        bool off = tenant->status == "DISABLED";

        {
            std::scoped_lock lock(desk.mutex);

            desk.verdicts[name] = {tenant->status, Clock::now()};

            if (name == kStrangers)
            {
                desk.strangers_off = off;
            }
        }

        if (name == kStrangers)
        {
            off ? ansekai::site::alerts::raise("ready mail strangers", "Codes to new addresses wait", "Amazon stopped the tenant " + name + ", bring it back there once the reason is gone")
                : ansekai::site::alerts::clear("ready mail strangers");
            return;
        }

        auto user = name.substr(2);
        auto now = database.query("SELECT COALESCE(mail_stopped, ''), COALESCE(mail_stopped_why, '') FROM users WHERE id = $1", {user});

        if (now.empty())
        {
            return;
        }

        if (off && *now.front()[0] != "all")
        {
            ansekai::game_mail::post::stop(database, user, "all", "amazon");
        }
        else if (!off && *now.front()[1] == "amazon")
        {
            ansekai::game_mail::post::stop(database, user, "", "");
        }
    }

    // A tenant in its three steps, each is a call of its own
    bool make_tenant(Database &database, const std::string &name)
    {
        std::string arn;

        for (int step = 0; step < 3; step++)
        {
            if (std::string words = ses::make_tenant(name, step, arn); !words.empty())
            {
                std::cerr << "the tenant " << name << " can't be made at Amazon: " << words << std::endl;
                return false;
            }

            std::this_thread::sleep_for(ses::faked() ? std::chrono::milliseconds(1) : std::chrono::milliseconds(1100));
        }

        if (name == kStrangers)
        {
            database.query("UPDATE site_settings SET ready_mail_strangers_at = now()");
        }
        else if (name != kChecks)
        {
            database.query("UPDATE users SET mail_tenant_at = now() WHERE id = $1", {name.substr(2)});
        }

        std::scoped_lock lock(desk.mutex);

        desk.strangers = desk.strangers || name == kStrangers;

        return true;
    }

    // Two mails to addresses of Amazon for this: one always comes back and one is always called spam. They go the way of all others, and what becomes of them has to
    // find its way back too
    void begin_check(Database &database)
    {
        bool strangers = [] { std::scoped_lock lock(desk.mutex); return desk.strangers; }();

        if (!strangers)
        {
            make_tenant(database, kStrangers);
        }

        // A tenant of its own: when Amazon stops the one for new addresses the check still says whether the way back works
        make_tenant(database, kChecks);

        for (const char *to : {"bounce@simulator.amazonses.com", "complaint@simulator.amazonses.com"})
        {
            std::string token = ansekai::auth::random_token(16);
            Letter letter{.from = "check@" + ses::domain(), .sender_name = "", .to = to, .subject = "A check of this server", .text = "Nobody reads this.", .html = "", .pictures = {}, .token = token, .headers = {}};
            std::string id = *database.query("INSERT INTO ready_mails (token, kind, to_key, state, why, sending_at) VALUES ($1, 'check', '', 'sending', $2, now()) RETURNING id", {token, ses::fingerprint()}).front()[0];
            auto answer = ses::send({.id = id, .from = letter.from, .to = to, .message = ansekai::game_mail::write_letter(letter), .tenant = kChecks, .game = "check", .kind = "check"});
            bool sent = answer.result == ses::Result::Sent;

            database.query("UPDATE ready_mails SET state = $2, message_id = $3 WHERE id = $1::bigint", {id, sent ? "sent" : "refused", sent ? answer.message_id : answer.words});

            if (!sent)
            {
                std::cerr << "the check of the mails of games didn't go out: " << answer.words << std::endl;
                return;
            }
        }
    }

    // Did both of the last check come back
    void settle_check(Database &database)
    {
        bool well = [] { std::scoped_lock lock(desk.mutex); return desk.account && desk.trouble.empty(); }();

        if (well)
        {
            database.query("UPDATE site_settings SET ready_mail_checked_at = now(), ready_mail_checked_for = $1 WHERE EXISTS (SELECT 1 FROM (SELECT * FROM ready_mails WHERE kind = 'check' "
                           "ORDER BY id DESC LIMIT 2) c HAVING count(*) = 2 AND bool_and(c.why = $1 AND c.state = 'sent' AND c.created_at > now() - interval '1 hour') AND bool_or(c.bounced_at IS NOT NULL) "
                           "AND bool_or(c.complained_at IS NOT NULL) AND min(c.created_at) > COALESCE((SELECT ready_mail_checked_at FROM site_settings), '-infinity'))",
                           {ses::fingerprint()});
        }
    }

    // How many came back of everybody, and of each developer. Mailboxes and not mails, and no tests. No developer counts for more than what holds back that one alone,
    // so a stranger with made up addresses in one game can't hold back the others
    void count_bounces(Database &database)
    {
        auto all = database.query(std::format("SELECT COALESCE(sum(least(back, {})), 0)::bigint, COALESCE(sum(people), 0)::bigint FROM (SELECT count(DISTINCT to_key) FILTER (WHERE bounced_at IS NOT NULL) AS back, "
                                              "count(DISTINCT to_key) AS people FROM ready_mails WHERE state = 'sent' AND kind IN ('text', 'code') AND sending_at > greatest(now() - interval '1 day', "
                                              "(SELECT COALESCE(ready_mail_counts_from, '-infinity') FROM site_settings)) GROUP BY owner_id) o",
                                              kStopBounces - 1))
                       .front();
        int64_t bounces = std::stoll(*all[0]);
        int64_t sent = std::stoll(*all[1]);
        bool many = bounces >= kBrakeBounces && bounces * 100 >= sent * kBrakeUnproven;
        bool too_many = bounces >= kBrakeBounces && bounces * 100 >= sent * kBrakeTexts;

        {
            std::scoped_lock lock(desk.mutex);

            desk.hold_unproven = many;
            desk.hold_texts = too_many;
        }

        if (many)
        {
            ansekai::site::alerts::raise("ready mail bounces", "Many mails of games come back", std::format("{} of {} in a day. {} wait until it is better", bounces, sent, too_many ? "Mails of code and codes to new addresses" : "Codes to new addresses"));
        }
        else
        {
            ansekai::site::alerts::clear("ready mail bounces");
        }

        // Each mailbox counts once, whoever presses "spam" ten times is one person. Only mails of code: what a stranger makes come back is nobody's fault
        for (const auto &row : database.query(std::format("SELECT m.owner_id, count(DISTINCT m.to_key) FILTER (WHERE m.complained_at IS NOT NULL) >= {0} AND "
                                                           "count(DISTINCT m.to_key) FILTER (WHERE m.complained_at IS NOT NULL) * 1000 >= count(DISTINCT m.to_key) * {1} FROM ready_mails m JOIN users u ON u.id = m.owner_id "
                                                           "WHERE m.kind = 'text' AND m.state = 'sent' AND m.sending_at > greatest(now() - interval '7 days', COALESCE(u.mail_lifted_at, '-infinity')) AND u.mail_stopped IS NULL "
                                                           "GROUP BY m.owner_id HAVING (count(DISTINCT m.to_key) FILTER (WHERE m.complained_at IS NOT NULL) >= {0} AND "
                                                           "count(DISTINCT m.to_key) FILTER (WHERE m.complained_at IS NOT NULL) * 1000 >= count(DISTINCT m.to_key) * {1}) OR "
                                                           "(count(DISTINCT m.to_key) FILTER (WHERE m.bounced_at IS NOT NULL) >= {2} AND count(DISTINCT m.to_key) FILTER (WHERE m.bounced_at IS NOT NULL) * 1000 >= count(DISTINCT m.to_key) * {3})",
                                                           kStopComplaints, kStopComplaintsShare, kStopBounces, kStopBouncesShare)))
        {
            ansekai::game_mail::post::stop(database, *row[0], "texts", *row[1] == "t" ? "complaints" : "bounces");
        }
    }

    // One event, written down before it leaves the queue: it comes again when this fails
    void hear(Database &database, const ses::Event &event)
    {
        bool number = !event.mail.empty() && event.mail.size() < 19 && std::ranges::all_of(event.mail, [](char sign) { return sign >= '0' && sign <= '9'; });

        if (event.kind == ses::Event::Kind::Other || !number)
        {
            return;
        }

        ansekai::db::Transaction transaction(database, kPatience);
        bool bounce = event.kind == ses::Event::Kind::Bounce;
        auto rows = database.query(bounce ? "UPDATE ready_mails SET bounced_at = now() WHERE id = $1::bigint AND bounced_at IS NULL RETURNING to_key, owner_id, kind, tagged"
                                          : "UPDATE ready_mails SET complained_at = now() WHERE id = $1::bigint AND complained_at IS NULL RETURNING to_key, owner_id, kind, tagged",
                                   {event.mail});

        if (!rows.empty() && *rows.front()[2] != "check")
        {
            // A mailbox that isn't there is there for nobody, but only for a while: it may be made again. Whoever called a mail spam wants no more of this developer.
            // Any other mail that came back holds back the next ones of this developer alone, but no code: the server over there may only have disliked that mail.
            // An address with a plus says nothing about the mailbox before it, a stranger could close one with an address that never was
            bool gone = bounce && event.gone && *rows.front()[3] != "t";

            database.query(std::format("INSERT INTO ready_blocked (to_key, owner_id, reason, until) VALUES ($1, $2, $3, {}) ON CONFLICT (to_key, owner_id, reason) DO UPDATE SET until = EXCLUDED.until, created_at = now()",
                                       bounce ? std::format("now() + interval '{} days'", gone ? kBlockedDays : kReturnedDays) : "NULL"),
                           {*rows.front()[0], gone ? std::nullopt : rows.front()[1], gone ? "bounced" : bounce ? "returned" : "complained"});
        }

        transaction.commit();
    }

    // Listens to the queue, on a thread of its own: a question waits there until something happened
    void listen(const std::stop_token &stop)
    {
        std::mutex mutex;
        std::condition_variable_any wait;

        while (!stop.stop_requested())
        {
            // What the queue gives one server the other one never hears: a main that isn't sure to be the main leaves it alone
            bool ok = ansekai::office::papers::may_send();

            try
            {
                for (const ses::Event &event : ok ? ses::events(ok, stop) : std::vector<ses::Event>())
                {
                    hear(ansekai::db::thread_connection(), event);
                    ses::done(event);
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "what became of a mail couldn't be written down, it comes again: " << reason(error) << std::endl;
                ok = false;
            }

            if (ok)
            {
                std::scoped_lock lock(desk.mutex);

                desk.heard = Clock::now();
            }
            else
            {
                std::unique_lock lock(mutex);

                wait.wait_for(lock, stop, ses::faked() ? std::chrono::milliseconds(200) : std::chrono::seconds(5), [] { return false; });
            }
        }
    }

    // One thing that asks Amazon, if there is one to do. False when there was none
    bool ask_one(Database &database, Clock::time_point &looked)
    {
        std::string make;
        std::string look;
        bool check = false;

        {
            std::scoped_lock lock(desk.mutex);
            auto now = Clock::now();

            std::erase_if(desk.made, [now](const auto &entry) { return now - entry.second > std::chrono::hours(1); });
            std::erase_if(desk.verdicts, [now](const auto &entry) { return now - entry.second.at > std::chrono::hours(1); });

            if (now - looked >= (ses::faked() ? std::chrono::seconds(1) : std::chrono::minutes(5)) || desk.look_now)
            {
                desk.look_now = false;
                looked = now;
            }
            else if (!desk.make.empty())
            {
                make = desk.make.front();
                desk.make.pop_front();
                desk.made[make] = now;
            }
            else if (!desk.look_at.empty())
            {
                look = desk.look_at.front();
                desk.look_at.pop_front();
            }
            else if (desk.check)
            {
                check = true;
            }
            else
            {
                return false;
            }
        }

        if (!make.empty())
        {
            bool made = false;

            try
            {
                made = make_tenant(database, make);
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                std::cerr << "the tenant " << make << " couldn't be written down: " << reason(error) << std::endl;
            }

            // Codes of a game wait for it, so it is tried again in a minute
            if (!made)
            {
                std::scoped_lock lock(desk.mutex);

                desk.made[make] = Clock::now() - std::chrono::minutes(59);
            }
        }
        else if (!look.empty())
        {
            look_at_tenant(database, look);
        }
        else if (check)
        {
            // The page of the admin waits until both mails went out, or couldn't
            struct Over
            {
                ~Over()
                {
                    std::scoped_lock lock(desk.mutex);

                    desk.check = false;
                }
            } over;

            begin_check(database);
        }
        else
        {
            look_at_account();

            // Without an answer everything waits, so the next question comes soon
            if (std::scoped_lock lock(desk.mutex); desk.unanswered > 0 || !desk.account)
            {
                looked -= std::chrono::minutes(5) - std::chrono::seconds(desk.unanswered < 10 ? 10 : 60);
            }

            // Developers that Amazon stopped: nobody tells us when it lets them go
            for (const auto &row : database.query("SELECT id FROM users WHERE mail_stopped_why = 'amazon' LIMIT 100"))
            {
                std::scoped_lock lock(desk.mutex);

                ask_for_look(tenant_of(*row[0]));
            }

            std::scoped_lock lock(desk.mutex);

            if (desk.strangers_off)
            {
                ask_for_look(kStrangers);
            }
        }

        return true;
    }

    // Mails that went out while the database was away
    void save_unsaved(Database &database)
    {
        std::vector<std::pair<std::string, std::string>> unsaved;

        {
            std::scoped_lock lock(desk.mutex);

            unsaved.swap(desk.unsaved);
        }

        for (std::size_t place = 0; place < unsaved.size(); place++)
        {
            try
            {
                database.query("UPDATE ready_mails SET state = 'sent', message_id = $2 WHERE id = $1::bigint", {unsaved[place].first, unsaved[place].second});
            }
            catch (const std::exception &)
            {
                std::scoped_lock lock(desk.mutex);

                desk.unsaved.insert(desk.unsaved.end(), unsaved.begin() + static_cast<std::ptrdiff_t>(place), unsaved.end());
                throw;
            }
        }
    }

    void clean(Database &database)
    {
        database.query(std::format("DELETE FROM ready_mails WHERE id IN (SELECT id FROM ready_mails WHERE created_at < now() - interval '{} days' ORDER BY created_at LIMIT 5000)", kKeptDays));
        database.query("DELETE FROM ready_blocked WHERE until < now()");
        database.query("DELETE FROM mail_testers WHERE (removed_at IS NOT NULL AND invited_at < now() - interval '2 days') OR (confirmed_at IS NULL AND invited_at < now() - interval '8 days')");
        database.query(std::format("DELETE FROM ready_names WHERE released_at < now() - interval '{} days' AND NOT closed", kRestDays));
    }
} // namespace

/**
 * Read the settings
 */
void ansekai::game_mail::post::configure(const core::Config &config)
{
    ses::configure(config);
    testers::set_site(config.public_url);
}

/**
 * Is it open
 */
bool ansekai::game_mail::post::open()
{
    std::scoped_lock lock(desk.mutex);

    return desk.open;
}

/**
 * Hand one mail to Amazon
 */
Handed ansekai::game_mail::post::send(const json &mail, const std::string &member)
{
    auto came = Clock::now();
    auto wish = wish_from(mail, member);

    if (!wish)
    {
        return refused("written");
    }

    Door door(!member.empty(), wish->kind == "code");

    if (!door.inside())
    {
        return later(door.closing() ? 5 : 1, door.closing() ? "stopping" : "pace");
    }

    if (!open())
    {
        bool read = [] { std::scoped_lock lock(desk.mutex); return desk.read; }();

        return read || !ses::configured() ? later(600, "off", "all") : later(5, "starting");
    }

    auto &database = db::thread_connection();
    auto rows = database.query(std::string("SELECT g.owner_id, COALESCE(u.email, ''), COALESCE(n.name, ''), g.home, " ANSEKAI_GAME_STOPPED("g", "u") ", u.mail_tenant_at IS NOT NULL, "
                                           "COALESCE(u.mail_stopped_why, ''), ") +
                                   kStandingColumns + " FROM games g JOIN users u ON u.id = g.owner_id LEFT JOIN ready_names n ON n.game_id = g.id AND n.released_at IS NULL AND NOT n.closed WHERE g.id = $1",
                               {wish->game});

    // Only the server a game lives on sends for it. What it says about the game or its developer counts for nothing
    std::string home = rows.empty() ? "" : *rows.front()[3];
    bool here = home.empty() || home == site::settings()->node_name;

    if (rows.empty() || (member.empty() ? !here : home != member))
    {
        return refused("no_address");
    }

    // The name was taken away. The game may have another address that goes on, and a new name lets the mails go
    if (rows.front()[2]->empty())
    {
        return later(3600, "no_address", "all");
    }

    if (*rows.front()[4] == "t")
    {
        return later(600, "game_stopped");
    }

    Owner owner{.id = *rows.front()[0], .email = *rows.front()[1], .standing = standing_from(rows.front(), 7), .address = *rows.front()[2] + "@" + ses::domain(), .stopped_why = *rows.front()[6],
                .tenant = *rows.front()[5] == "t"};
    bool stranger = wish->kind == "code" && !wish->proven;

    if (owner.standing.stopped == "all" || (owner.standing.stopped == "texts" && wish->kind == "text"))
    {
        return later(3600, "stopped", wish->kind == "text" ? "texts" : "mail");
    }

    if (wish->kind != "test" && mail_day(owner.standing) == 0)
    {
        return later(3600, "plan", wish->kind == "text" ? "texts" : "mail");
    }

    // The home read it from the row of the player, and a mail of code goes to nobody who never proved the address
    if (wish->kind == "text" && !wish->proven)
    {
        return refused("not_verified");
    }

    if (!strict_address(wish->letter.to))
    {
        return refused("no_address");
    }

    if (wish->kind == "test" && !testers::may_get(database, owner.id, owner.email, wish->letter.to))
    {
        return refused("no_tester");
    }

    wish->letter.from = owner.address;
    wish->letter.sender_name = stranger || closed_sender(wish->letter.sender_name) ? "" : wish->letter.sender_name;

    if (!wish->reply_to.empty() && testers::may_get(database, owner.id, owner.email, wish->reply_to))
    {
        wish->letter.headers.emplace_back("Reply-To", "<" + wish->reply_to + ">");
    }

    std::string leave = wish->kind == "test" ? testers::leave_link(owner.id, owner.email, wish->letter.to) : wish->kind == "text" ? wish->unsubscribe : "";

    if (leave.starts_with("https://"))
    {
        wish->letter.headers.emplace_back("List-Unsubscribe", "<" + leave + ">");
        wish->letter.headers.emplace_back("List-Unsubscribe-Post", "List-Unsubscribe=One-Click");
    }

    std::string message;

    try
    {
        message = write_letter(wish->letter);
    }
    catch (const std::exception &error)
    {
        std::cerr << "a mail of game " << wish->game << " isn't in its form: " << error.what() << std::endl;
        return refused("written");
    }

    std::string tenant = stranger ? kStrangers : tenant_of(owner.id);

    {
        std::scoped_lock lock(desk.mutex);

        if (stranger ? !desk.strangers : !owner.tenant)
        {
            ask_for_tenant(tenant);
            return later(ses::faked() ? 1 : 5, "tenant");
        }
    }

    Taken taken;

    try
    {
        taken = take(database, *wish, owner, testers::key_of(wish->letter.to), came);
    }
    catch (const std::exception &)
    {
        std::scoped_lock lock(desk.mutex);

        // Another mail finds out whether Amazon is back
        desk.trying = false;
        throw;
    }

    if (taken.answer)
    {
        return *taken.answer;
    }

    auto answer = ses::send({.id = taken.id, .from = owner.address, .to = wish->letter.to, .message = std::move(message), .tenant = tenant, .game = wish->game, .kind = wish->kind});

    Handed handed = judged(answer, *wish, tenant, taken.looked);

    // A mail that went out is one, whether this can be written now or not. It would go again else
    if (!write(database, taken.id, taken.tries, handed, answer.message_id) && handed.result == "sent")
    {
        std::scoped_lock lock(desk.mutex);

        desk.unsaved.emplace_back(taken.id, answer.message_id);
    }

    return handed;
}

/**
 * Take a name for a game
 */
json ansekai::game_mail::post::take_name(const json &wish, const std::string &member)
{
    auto wrong = [](const char *word) { return json{{"error", word}}; };
    std::string game = text_in(wish, "game");
    std::string name = text_in(wish, "name");
    std::string reply_to = text_in(wish, "replyTo");

    if (!open())
    {
        return wrong("ready_off");
    }

    auto &database = db::thread_connection();
    auto rows = core::is_uuid(game) ? database.query("SELECT g.owner_id, COALESCE(u.email, ''), g.home, u.mail_tenant_at IS NOT NULL FROM games g JOIN users u ON u.id = g.owner_id "
                                                     "WHERE g.id = $1 AND g.deleted_at IS NULL",
                                                     {game})
                                    : db::Rows{};
    std::string home = rows.empty() ? "" : *rows.front()[2];

    if (rows.empty() || (member.empty() ? !home.empty() && home != site::settings()->node_name : home != member))
    {
        return wrong("game_not_found");
    }

    const std::string &owner = *rows.front()[0];

    if (!reply_to.empty() && !testers::may_get(database, owner, *rows.front()[1], reply_to))
    {
        return wrong("reply_to_unknown");
    }

    if (*rows.front()[3] != "t")
    {
        std::scoped_lock lock(desk.mutex);

        ask_for_tenant(tenant_of(owner));
    }

    db::Transaction transaction(database, kPatience);
    db::line_up(database, "ready name " + game);

    auto has = database.query("SELECT name, used FROM ready_names WHERE game_id = $1 AND released_at IS NULL AND NOT closed", {game});

    // Players said no to this address or answer to it, it stays with the game
    if (!has.empty() && (*has.front()[1] == "t" || *has.front()[0] == name || name.empty()))
    {
        return {{"address", *has.front()[0] + "@" + ses::domain()}};
    }

    if (!valid_ready_name(name))
    {
        return wrong("invalid_name");
    }

    if (closed_name(name))
    {
        return wrong("name_reserved");
    }

    // One name for a game, and nobody ever got a mail from the old one. It stays when the new one can't be had: nothing is saved then
    if (!has.empty())
    {
        database.query("DELETE FROM ready_names WHERE name = $1 AND NOT used", {*has.front()[0]});
    }

    // Free, or of a deleted game: that one rests for a while, and only its developer gets it before
    auto taken = database.query(std::format("INSERT INTO ready_names (name, game_id, owner_id) VALUES ($1, $2, $3) ON CONFLICT (name) DO UPDATE SET game_id = EXCLUDED.game_id, owner_id = EXCLUDED.owner_id, "
                                            "used = false, created_at = now(), released_at = NULL WHERE NOT ready_names.closed AND ready_names.released_at IS NOT NULL "
                                            "AND (ready_names.owner_id = EXCLUDED.owner_id OR ready_names.released_at < now() - interval '{} days') RETURNING 1",
                                            kRestDays),
                                {name, game, owner});

    if (taken.empty())
    {
        return wrong("name_taken");
    }

    transaction.commit();

    return {{"address", name + "@" + ses::domain()}};
}

/**
 * The name of a deleted game
 */
void ansekai::game_mail::post::release_name(Database &database, const std::string &game_id)
{
    database.query("DELETE FROM ready_names WHERE game_id = $1 AND NOT used AND NOT closed", {game_id});
    database.query("UPDATE ready_names SET released_at = now() WHERE game_id = $1 AND released_at IS NULL", {game_id});
}

/**
 * Hold back a developer, or let the mails go again
 */
void ansekai::game_mail::post::stop(Database &database, const std::string &user_id, const std::string &level, const std::string &why)
{
    auto changed = database.query("UPDATE users SET mail_stopped = NULLIF($2, ''), mail_stopped_why = NULLIF($3, ''), mail_stopped_at = CASE WHEN $2 = '' THEN NULL ELSE now() END, "
                                  "mail_lifted_at = CASE WHEN $2 = '' THEN now() ELSE mail_lifted_at END, account_revision = account_revision + 1 WHERE id = $1 AND COALESCE(mail_stopped, '') <> $2 RETURNING email",
                                  {user_id, level, level.empty() ? "" : why});

    if (changed.empty())
    {
        return;
    }

    try_again(database, user_id);
    network::homes::push_user(database, user_id);
    std::cerr << "mails of the developer " << user_id << (level.empty() ? " go again" : " are stopped, " + level + ": " + why) << std::endl;

    if (!level.empty())
    {
        mail::send_to_user(database, user_id, mail::templates::kReadyMailStopped, {{"level", level}, {"why", why}});
    }

    // The admin who pressed the button knows it
    if (!level.empty() && why != "admin")
    {
        site::alerts::tell("The mails of a developer are stopped", changed.front()[0].value_or(user_id) + ": " + why + (level == "all" ? ", codes too" : ", codes go on"));
    }
}

/**
 * Everything the settings of a game show
 */
json ansekai::game_mail::post::overview(Database &database, const std::string &user_id, const std::string &email, const std::string &game_id)
{
    if (!open())
    {
        return {{"open", false}};
    }

    auto row = database.query(std::string("SELECT ") + kStandingColumns + ", COALESCE(u.mail_stopped_why, ''), to_char(u.mail_stopped_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM users u WHERE u.id = $1", {user_id});

    if (row.empty())
    {
        return {{"open", false}};
    }

    Standing standing = standing_from(row.front(), 0);
    auto or_null = [](const std::string &text) { return text.empty() ? json(nullptr) : json(text); };
    auto name = database.query("SELECT name, used FROM ready_names WHERE game_id = $1 AND released_at IS NULL AND NOT closed", {game_id});
    auto counts = database.query("SELECT count(*) FILTER (WHERE kind IN ('text', 'code')), count(*) FILTER (WHERE kind IN ('text', 'code') AND game_id = $2), count(*) FILTER (WHERE kind = 'test') FROM ready_mails "
                                 "WHERE owner_id = $1 AND state IN ('sending', 'sent', 'unsure') AND sending_at > now() - interval '1 day'",
                                 {user_id, game_id})
                      .front();
    auto asked = database.query("SELECT wanted, status, granted FROM mail_limit_requests WHERE user_id = $1", {user_id});
    bool full = [] { std::scoped_lock lock(desk.mutex); return desk.account && desk.account->most_a_day >= 0 && desk.account->sent + desk.handed >= desk.account->most_a_day * kTextsEnd; }();

    return {{"open", true},
            {"domain", ses::domain()},
            {"name", name.empty() ? json(nullptr) : json(*name.front()[0])},
            {"used", !name.empty() && *name.front()[1] == "t"},
            {"day", mail_day(standing)},
            {"textsDay", texts_a_day(mail_day(standing))},
            {"sent", std::stoll(*counts[0])},
            {"sentHere", std::stoll(*counts[1])},
            {"tests", std::stoll(*counts[2])},
            {"testsDay", kTestsADay},
            {"full", full},
            {"stopped", or_null(standing.stopped)},
            {"stoppedWhy", or_null(*row.front()[4])},
            {"stoppedAt", or_null(row.front()[5].value_or(""))},
            {"testers", testers::list_json(database, user_id, email)},
            {"request", asked.empty() ? json(nullptr) : json{{"wanted", std::stoi(*asked.front()[0])}, {"status", *asked.front()[1]}, {"granted", asked.front()[2] ? json(std::stoi(*asked.front()[2])) : json(nullptr)}}},
            {"dollarsPerThousand", usage::kDollarsPerThousandMails}};
}

/**
 * What the admin sees
 */
json ansekai::game_mail::post::admin_view(Database &database)
{
    auto row = database.query("SELECT ready_mail, to_char(ready_mail_checked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ready_mail_checked_for = $1 FROM site_settings", {ses::fingerprint()}).front();
    auto check = database.query("SELECT COALESCE(bool_and(state = 'sent'), false), COALESCE(bool_or(bounced_at IS NOT NULL), false), COALESCE(bool_or(complained_at IS NOT NULL), false), "
                                "COALESCE(max(message_id) FILTER (WHERE state = 'refused'), ''), to_char(max(created_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                "COALESCE(max(created_at) > now() - interval '5 minutes' AND bool_and(state IN ('sending', 'sent')) AND "
                                "max(created_at) > COALESCE((SELECT ready_mail_checked_at FROM site_settings), '-infinity'), false) "
                                "FROM (SELECT * FROM ready_mails WHERE kind = 'check' AND why = $1 ORDER BY id DESC LIMIT 2) c",
                                {ses::fingerprint()})
                     .front();
    auto week = database.query("SELECT count(*), count(*) FILTER (WHERE bounced_at IS NOT NULL), count(*) FILTER (WHERE complained_at IS NOT NULL) FROM ready_mails WHERE state = 'sent' AND kind <> 'check' "
                               "AND sending_at > now() - interval '7 days'")
                    .front();
    json view = {{"configured", ses::configured()},
                 {"region", ses::region()},
                 {"domain", ses::domain()},
                 {"on", *row[0] == "t"},
                 {"checkedAt", *row[2] == "t" && row[1] ? json(*row[1]) : json(nullptr)},
                 {"check", check[4] ? json{{"at", *check[4]}, {"sent", *check[0] == "t"}, {"bounce", *check[1] == "t"}, {"complaint", *check[2] == "t"}, {"problem", *check[3]}} : json(nullptr)},
                 {"week", {{"sent", std::stoll(*week[0])}, {"bounced", std::stoll(*week[1])}, {"complained", std::stoll(*week[2])}}}};

    std::scoped_lock lock(desk.mutex);

    view["checking"] = desk.check || *check[5] == "t"; // Until both came back, that takes some seconds
    view["account"] = desk.account ? json{{"day", desk.account->most_a_day}, {"second", desk.account->most_a_second}, {"sent", desk.account->sent + desk.handed}, {"standing", desk.account->standing}} : json(nullptr);
    view["trouble"] = desk.trouble.empty() ? json(nullptr) : json(desk.trouble);
    view["holdUnproven"] = desk.hold_unproven;
    view["strangersOff"] = desk.strangers_off;
    view["holdTexts"] = desk.hold_texts;
    view["deaf"] = Clock::now() - desk.heard > kDeaf;

    return view;
}

/**
 * What came back before now counts for nothing any more
 */
void ansekai::game_mail::post::count_from_now(Database &database)
{
    database.query("UPDATE site_settings SET ready_mail_counts_from = now()");
    count_bounces(database);
}

/**
 * The admin wants a check
 */
void ansekai::game_mail::post::check()
{
    std::scoped_lock lock(desk.mutex);

    desk.check = true;
}

/**
 * Turn it on or off
 */
bool ansekai::game_mail::post::turn(Database &database, bool on)
{
    auto changed = database.query("UPDATE site_settings SET ready_mail = $1 WHERE NOT $1::boolean OR (ready_mail_checked_at IS NOT NULL AND ready_mail_checked_for = $2) RETURNING 1", {on ? "t" : "f", ses::fingerprint()});

    read_switch(database);

    return !changed.empty();
}

/**
 * No mail begins any more
 */
void ansekai::game_mail::post::close_door()
{
    std::scoped_lock lock(desk.mutex);

    desk.closing = true;
}

/**
 * Wait for the ones on their way
 */
void ansekai::game_mail::post::wait_until_quiet()
{
    std::unique_lock lock(desk.mutex);

    desk.quiet.wait_for(lock, std::chrono::seconds(6), [] { return desk.inside == 0; });
}

/**
 * Look after the mails of all games
 */
void ansekai::game_mail::post::run(std::stop_token stop)
{
    if (!ses::configured() || site::settings()->role == "node")
    {
        return;
    }

    std::jthread ear([](const std::stop_token &end) { listen(end); });
    std::mutex mutex;
    std::condition_variable_any wait;
    // This clock begins with the machine, so "never" is long before now and not its zero
    Clock::time_point counted = Clock::now() - std::chrono::hours(24);
    Clock::time_point looked = counted;
    Clock::time_point cleaned = counted;
    Clock::time_point checked = counted;

    while (!stop.stop_requested())
    {
        try
        {
            auto &database = db::thread_connection();
            auto now = Clock::now();

            read_switch(database);
            save_unsaved(database);
            ask_one(database, looked);

            if (now - counted >= (ses::faked() ? std::chrono::milliseconds(300) : std::chrono::seconds(30)))
            {
                counted = now;
                settle_check(database);
                count_bounces(database);
            }

            // Once a day, and once an hour while it doesn't come back
            bool old = [now] { std::scoped_lock lock(desk.mutex); return desk.open && desk.checked && now - *desk.checked >= std::chrono::hours(24); }();

            if (old && now - checked >= std::chrono::hours(1))
            {
                checked = now;
                check();
            }

            if (now - cleaned >= std::chrono::hours(1))
            {
                cleaned = now;
                clean(database);
            }

            bool stale = [now] { std::scoped_lock lock(desk.mutex); return desk.open && desk.checked && now - *desk.checked > kStale; }();

            stale ? site::alerts::raise("ready mail check", "The check of the mails doesn't come back", "Its bounce or its complaint is missing for a day. Mails of code and tests wait, codes go on")
                  : site::alerts::clear("ready mail check");

            bool deaf = [now] { std::scoped_lock lock(desk.mutex); return now - desk.heard > kDeaf; }();

            deaf ? site::alerts::raise("ready mail queue", "Nobody hears which mails come back", "The queue at Amazon doesn't answer. Mails of code wait, codes go on") : site::alerts::clear("ready mail queue");
        }
        catch (const std::exception &error)
        {
            std::cerr << "looking after the mails over Amazon failed: " << reason(error) << std::endl;
        }

        std::unique_lock lock(mutex);

        wait.wait_for(lock, stop, ses::faked() ? std::chrono::milliseconds(100) : std::chrono::milliseconds(1100), [] { return false; });
    }
}
