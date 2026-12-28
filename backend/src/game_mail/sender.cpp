#include "ansekai/game_mail/sender.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/core/crashes.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/core/thread_pool.hpp"
#include "ansekai/game_mail/accounts.hpp"
#include "ansekai/game_mail/choices.hpp"
#include "ansekai/game_mail/letter.hpp"
#include "ansekai/game_mail/smtp.hpp"
#include "ansekai/game_mail/templates.hpp"
#include "ansekai/games/games.hpp"
#include "ansekai/players/codes.hpp"
#include "ansekai/site/site.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Connection;
using ansekai::game_mail::Letter;
using ansekai::game_mail::MailServer;
using ansekai::game_mail::Outcome;
using ansekai::game_mail::Stage;
using ansekai::game_mail::TestServer;
using ansekai::game_mail::Watch;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr unsigned kFastThreads = 48;
constexpr unsigned kSlowThreads = 16;      // For servers nobody knows yet and for those that took their time: they wait for each other and for nobody else
constexpr unsigned kTestThreads = 8;       // Only for tests: whoever connects an account never stands behind the slow ones of others
constexpr int kOfGame = 2;                 // Accounts of one game that send at once
constexpr int kOfOwner = 6;                // And of one customer, with all games
constexpr int kBatch = 5;                  // Mails over one connection, providers don't like a login for every mail. A slow one gets one, the others wait for its place
constexpr int kCandidates = 200;
constexpr int kLeaseMinutes = 15;          // Longer than a batch can take. A mail that was taken is free again after it, a server that died sends it then
constexpr int kMaxTries = 8;
constexpr int kMaxTextTries = 3;           // Of a mail whose text was refused for good, the server may only have had a bad moment
constexpr int kTextsInRow = 3;             // Different mails that are refused so: what code sends rests then, the codes of players go on
constexpr int kTextsRestMinutes = 30;
constexpr int kMaxRests = 4;               // 5, 10, 20, 40 and then 60 minutes
constexpr int kRefusedLogins = 5;          // An hour, of one customer: more would get the address of this server blocked at the provider, for every other game too
constexpr std::chrono::seconds kSlow(5);
constexpr std::chrono::seconds kRound(1);
constexpr std::chrono::seconds kNothing(10);
constexpr std::chrono::seconds kLastMails(8); // Of a server that stops
constexpr std::chrono::minutes kCleanEvery(1);
constexpr ansekai::db::Limits kPatience{.statement = std::chrono::seconds(5), .lock = std::chrono::seconds(1)}; // Of the one thread that sends for everybody
constexpr int kCleanAtOnce = 1000;
constexpr int kCleanRounds = 60;          // In a minute, games send more than one round takes away
constexpr int kSharePlayers = 80;          // Of a day in percent: what code sends stops here
constexpr int kShareUnproven = 90;         // Codes to addresses nobody proved stop here, a stranger can ask for them. The rest is for players with a proven one
constexpr int kSoloPace = 10;              // Mails of code a minute, of a customer without a plan
constexpr int kPace = 60;                  // Of a game of the others

namespace
{
    std::mutex mutex;
    std::condition_variable_any changed;
    bool looks = false; // Somebody asked the sender to look
    std::optional<TestServer> test_server;

    // One mail on its way
    struct Item
    {
        std::string id;
        std::string type;
        std::string to;
        std::string message;
        std::function<std::string()> draw = {}; // Makes the message on the thread that sends it, for a mail whose pictures take time
        int attempts = 0;
        std::optional<Outcome> outcome; // None when it wasn't tried any more
    };

    // One account and a few of its mails, a thread sends them one after the other
    struct Job
    {
        std::string account;
        std::string game;
        std::string owner;
        std::string from;
        std::string saved; // When the account was saved last, what a mail says about it counts only as long as that is so
        MailServer server;
        bool slow = true;
        bool test = false;   // A test of its owner and nothing else
        bool broken = false; // This server couldn't even try
        std::vector<Item> items;
    };

    // The account can't send now, whichever mail it is
    bool of_account(const Outcome &outcome)
    {
        return outcome.stage == Stage::Connect || outcome.stage == Stage::Secure || outcome.stage == Stage::Login || outcome.stage == Stage::Sender || outcome.day_is_full;
    }

    // What went wrong, for the log of this server. The database says below it what stood in the row, and an address of a player is among that
    std::string_view reason(const std::exception &error)
    {
        std::string_view text = error.what();

        return text.substr(0, text.find('\n'));
    }

    const char *name_of(const Outcome &outcome)
    {
        constexpr std::array<const char *, 8> kNames{"connect", "secure", "login", "sender", "recipient", "data", "text", "sent"};

        return outcome.blocked       ? "blocked"
               : outcome.wrong_name  ? "certificate"
               : outcome.no_login    ? "no_login"
               : outcome.day_is_full ? "day_is_full"
               : outcome.unsure      ? "unsure"
                                     : kNames[static_cast<std::size_t>(outcome.stage)];
    }

    // Talks to the mail server, on a thread that never touches the database
    void send_all(Job &job, Watch &watch, const std::atomic<bool> &stopping, const std::optional<TestServer> &test)
    {
        // A fault in curl or in the TLS of this server would end it for everyone, whoever runs the other side. The game it happened for rests after the second time
        ansekai::core::crashes::Running running(job.game, job.owner);

        try
        {
            Connection connection(job.server, watch, test);

            for (Item &item : job.items)
            {
                // The ones that didn't start go back to their rows, the next start sends them
                if (stopping)
                {
                    return;
                }

                if (item.draw)
                {
                    item.message = item.draw();
                    item.draw = {};
                }

                item.outcome = connection.send(job.from, item.to, item.message);

                // This server stops: what surely didn't go out is as if it was never tried, the next start sends it
                if (item.outcome->stopped)
                {
                    if (!item.outcome->unsure)
                    {
                        item.outcome.reset();
                    }

                    return;
                }

                // The others would hear the same
                if (item.outcome->stage != Stage::Sent && of_account(*item.outcome))
                {
                    return;
                }

                // A server that takes its time goes on in the lane of the slow ones, whatever it said in the end
                if (item.outcome->took >= kSlow && !job.slow)
                {
                    return;
                }
            }
        }
        catch (const std::exception &error)
        {
            job.broken = true;
            std::cerr << "a mail of game " << job.game << " couldn't be sent: " << error.what() << std::endl;
        }
    }

    // How many mails code may still send in this minute. In memory: a restart gives a minute away and nothing more
    class Paces
    {
    public:
        int left(const std::string &whose, int most, Clock::time_point now)
        {
            auto &sent = sent_[whose];

            while (!sent.empty() && now - sent.front() >= std::chrono::minutes(1))
            {
                sent.pop_front();
            }

            return std::max(0, most - static_cast<int>(sent.size()));
        }

        void add(const std::string &whose, Clock::time_point now)
        {
            sent_[whose].push_back(now);
        }

        void clean(Clock::time_point now)
        {
            std::erase_if(sent_, [now](const auto &entry) { return entry.second.empty() || now - entry.second.back() >= std::chrono::hours(1); });
        }

    private:
        std::map<std::string, std::deque<Clock::time_point>> sent_;
    };

    // Everything the thread with the database knows. Nothing here is lost when the server stops: what counts is in the rows
    struct Sender
    {
        Watch watch;
        std::mutex done_mutex;
        std::vector<std::unique_ptr<Job>> done; // Jobs that ended and aren't written down yet
        std::set<std::string> accounts;         // They send now
        std::map<std::string, int> of_game;
        std::map<std::string, int> of_owner;
        int fast = 0;
        int slow = 0;
        int tests = 0;
        std::atomic<bool> stopping{false};
        std::vector<std::string> give_back;     // Mails that were taken when the database went away
        Paces paces;
        std::map<std::string, Clock::time_point> nothing; // Accounts that had mails but may send none of them, until then
        std::map<std::string, std::deque<Clock::time_point>> refused; // Logins, by customer
        ansekai::core::ThreadPool fast_pool{kFastThreads, kFastThreads};
        ansekai::core::ThreadPool slow_pool{kSlowThreads, kSlowThreads};
        ansekai::core::ThreadPool test_pool{kTestThreads, kTestThreads};
    };

    bool login_locked(Sender &sender, const std::string &owner, Clock::time_point now)
    {
        auto found = sender.refused.find(owner);

        if (found == sender.refused.end())
        {
            return false;
        }

        while (!found->second.empty() && now - found->second.front() >= std::chrono::hours(1))
        {
            found->second.pop_front();
        }

        return found->second.size() >= static_cast<std::size_t>(kRefusedLogins);
    }

    // The account rests for all of its mails, each time twice as long. A mail that wasn't refused itself loses no try
    void rest(Database &database, const Job &job, const Outcome &outcome)
    {
        database.query(std::format("UPDATE game_mail_accounts SET rest_until = now() + least(5 * power(2, rests), 60) * interval '1 minute', rests = least(rests + 1, {}), "
                                   "last_stage = $2, last_code = NULLIF($3::int, 0), last_error_at = now() WHERE id = $1 AND updated_at::text = $4",
                                   kMaxRests),
                       {job.account, name_of(outcome), std::to_string(outcome.code), job.saved});
    }

    // Only a mail that is still open, or one whose account was taken out while it was on its way: another one may have its key by now
    void finish(Database &database, const Item &item, const char *state, const Outcome &outcome)
    {
        // Who got what is nobody's business once it is done
        database.query("UPDATE game_mails SET state = $2, stage = $3, code = NULLIF($4::int, 0), done_at = now(), to_address = NULL, ticket_hash = NULL, params = NULL "
                       "WHERE id = $1::bigint AND (state = 'waiting' OR (state = 'unsure' AND stage = 'account'))",
                       {item.id, state, name_of(outcome), std::to_string(outcome.code)});
    }

    void again(Database &database, const Item &item, int minutes, const Outcome &outcome)
    {
        database.query("UPDATE game_mails SET next_at = now() + $2::int * interval '1 minute', stage = $3, code = NULLIF($4::int, 0) WHERE id = $1::bigint AND state = 'waiting'",
                       {item.id, std::to_string(minutes), name_of(outcome), std::to_string(outcome.code)});
    }

    // A list for ANY(), the ids are those of the database
    template <typename List, typename Take> std::string array_of(const List &list, Take take)
    {
        std::string text = "{";

        for (const auto &one : list)
        {
            if (std::string id = take(one); !id.empty())
            {
                text += (text.size() > 1 ? "," : "") + id;
            }
        }

        return text + "}";
    }

    // Mails of an account that was taken out meanwhile, and none of these went out: their keys are free again
    void never_left(Database &database, const std::string &ids)
    {
        database.query("UPDATE game_mails SET state = 'failed' WHERE id = ANY($1::bigint[]) AND state = 'unsure' AND stage = 'account'", {ids});
    }

    // Write down how a job went
    void settle(Sender &sender, Database &database, const Job &job)
    {
        ansekai::db::Transaction transaction(database, kPatience);

        // The account first, like everybody who changes both. Whoever holds it only makes its own mails wait, this one is written down in the next round then
        database.query("SELECT 1 FROM game_mail_accounts WHERE id = $1 FOR NO KEY UPDATE NOWAIT", {job.account});

        const Outcome *trouble = nullptr; // Of the account
        bool slow = false;                // It let one of them wait, and that one didn't arrive

        for (const Item &item : job.items)
        {
            // Something of this server failed, the mail may be the reason
            if (!item.outcome && job.broken)
            {
                database.query("UPDATE game_mails SET state = CASE WHEN type = 'test' OR attempts >= $2::int THEN 'failed' ELSE state END, stage = 'written', "
                               "done_at = CASE WHEN type = 'test' OR attempts >= $2::int THEN now() END, next_at = now() + interval '5 minutes' WHERE id = $1::bigint AND state = 'waiting'",
                               {item.id, std::to_string(kMaxTries)});
                database.query("UPDATE game_mails SET to_address = NULL, ticket_hash = NULL, params = NULL WHERE id = $1::bigint AND state = 'failed'", {item.id});
                continue;
            }

            // Not tried, or stopped by the account: it goes back as it was
            if (!item.outcome || (item.type != "test" && item.outcome->stage != Stage::Sent && of_account(*item.outcome)))
            {
                trouble = item.outcome ? &*item.outcome : trouble;
                database.query("UPDATE game_mails SET attempts = greatest(attempts - 1, 0), stage = NULL, next_at = now() + interval '5 seconds' WHERE id = $1::bigint AND state = 'waiting'",
                               {item.id});
                continue;
            }

            const Outcome &outcome = *item.outcome;

            slow = slow || (outcome.took >= kSlow && outcome.stage != Stage::Sent);

            if (outcome.stage == Stage::Sent)
            {
                finish(database, item, "sent", outcome);
                database.query("UPDATE game_mail_accounts SET last_sent_at = now(), rest_until = NULL, rests = 0, texts_refused = 0, last_stage = NULL, last_code = NULL, "
                               "tested_at = CASE WHEN $2::boolean THEN now() ELSE tested_at END, texts_rest_until = CASE WHEN $5::boolean THEN NULL ELSE texts_rest_until END, "
                               "slow_until = CASE WHEN $3::boolean THEN now() + interval '1 hour' WHEN slow_until = 'infinity' OR slow_until <= now() THEN NULL ELSE slow_until END "
                               "WHERE id = $1 AND updated_at::text = $4",
                               {job.account, item.type == "test" ? "t" : "f", outcome.took >= kSlow ? "t" : "f", job.saved, item.type == "custom" ? "t" : "f"});
                continue;
            }

            // The owner stands at the page and tries again
            if (item.type == "test")
            {
                trouble = of_account(outcome) ? &outcome : trouble;
                finish(database, item, outcome.unsure ? "unsure" : "failed", outcome);
                continue;
            }

            // It has the whole mail and never said yes. Once more for a code, somebody waits for it and the same code twice does no harm; never for anything else
            if (outcome.unsure)
            {
                if (item.type == "custom" || item.attempts >= 2)
                {
                    finish(database, item, "unsure", outcome);
                }
                else
                {
                    again(database, item, 1, outcome);
                }

                continue;
            }

            bool for_good = outcome.code >= 500;
            bool text = outcome.stage == Stage::Data || outcome.stage == Stage::Text;

            if ((for_good && !text) || (for_good && item.attempts >= kMaxTextTries) || item.attempts >= kMaxTries)
            {
                finish(database, item, "failed", outcome);
            }
            else
            {
                again(database, item, std::min(1 << std::min(item.attempts - 1, 6), 60), outcome);
            }

            // One text a spam filter doesn't like says nothing, several different ones do. Each counts at its first try, and only what code sends waits then:
            // a name that a filter knows must not keep the codes of all players back
            if (for_good && text && item.attempts == 1)
            {
                database.query("UPDATE game_mail_accounts SET texts_refused = texts_refused + 1, last_stage = $2, last_code = $3::int, last_error_at = now(), "
                               "texts_rest_until = CASE WHEN texts_refused + 1 >= $4::int THEN now() + $5::int * interval '1 minute' ELSE texts_rest_until END WHERE id = $1 AND updated_at::text = $6",
                               {job.account, name_of(outcome), std::to_string(outcome.code), std::to_string(kTextsInRow), std::to_string(kTextsRestMinutes), job.saved});
            }
        }

        if (slow)
        {
            database.query("UPDATE game_mail_accounts SET slow_until = greatest(slow_until, now() + interval '1 hour') WHERE id = $1 AND updated_at::text = $2", {job.account, job.saved});
        }

        if (trouble)
        {
            rest(database, job, *trouble);
        }

        never_left(database, array_of(job.items, [](const Item &item) { return item.id; }));
        transaction.commit();

        // Once, however often it took to write it down
        if (trouble && trouble->stage == Stage::Login && trouble->code >= 500)
        {
            sender.refused[job.owner].push_back(Clock::now());
        }
    }

    // A mail that isn't sent after all, the word says why
    struct NotSent
    {
        const char *stage;
    };

    using Images = std::map<std::string, std::string>; // The bytes of pictures by their ids

    // Everything the pictures of one mail are made of
    struct Drawing
    {
        ansekai::game_mail::Template content;
        std::map<std::string, std::string> values;
        std::shared_ptr<const Images> images;
    };

    std::map<std::string, std::string> names_in(const Drawing &drawing)
    {
        std::map<std::string, std::string> names;

        for (const std::string &name : ansekai::game_mail::names_of_pictures(drawing.content, drawing.values, *drawing.images))
        {
            names.emplace(name, "cid:" + name);
        }

        return names;
    }

    // The mail with its pictures in it
    std::string message_of(Letter letter, const Drawing &drawing)
    {
        auto pictures = ansekai::game_mail::drawn(drawing.content, drawing.values, *drawing.images);

        letter.pictures.assign(std::make_move_iterator(pictures.begin()), std::make_move_iterator(pictures.end()));

        return ansekai::game_mail::write_letter(letter);
    }

    // The mail of a template, for a player or for the owner who has a look at it
    Letter template_letter(Database &database, const Job &job, Item &item, const std::string &sender_name, const std::string &game_name, const std::string &player, const std::string &template_id,
                           int version, const std::string &params, const std::string &language, const std::shared_ptr<Images> &pictures, Drawing &drawing)
    {
        auto content = ansekai::game_mail::template_version(database, template_id, version);
        std::string link;

        if (!content)
        {
            throw NotSent{"template"};
        }

        if (item.type == "test")
        {
            link = ansekai::game_mail::sample_link();
        }
        else
        {
            // Everything about the player is read now: the address, whether it is proven, and what the player said no to while the mail waited
            auto rows = database.query("SELECT COALESCE(p.email, ''), p.email_verified_at IS NOT NULL, t.name FROM players p, mail_templates t WHERE p.id = $1 AND p.game_id = $2 AND t.id = $3",
                                       {player, job.game, template_id});

            if (rows.empty() || rows.front()[0]->empty() || *rows.front()[1] != "t")
            {
                throw NotSent{"no_address"};
            }

            item.to = *rows.front()[0];

            if (ansekai::game_mail::refused(database, player, template_id, *rows.front()[2], job.from))
            {
                throw NotSent{"opted_out"};
            }

            link = ansekai::game_mail::choice_link(database, {.game = job.game, .player = player, .email = item.to, .template_id = template_id, .template_name = *rows.front()[2], .address = job.from});
        }

        std::map<std::string, std::string> values;
        std::vector<std::string> wanted = ansekai::game_mail::images_of(*content);
        std::vector<std::string> missing;

        std::ranges::copy_if(wanted, std::back_inserter(missing), [&pictures](const std::string &id) { return !pictures->contains(id); });
        pictures->merge(ansekai::game_mail::images(database, job.game, missing));

        for (const auto &[name, value] : ansekai::core::parse_json(params).items())
        {
            values.emplace(name, value.is_string() ? value.get<std::string>() : "");
        }

        values = item.type == "test" ? ansekai::game_mail::samples(*content) : values;

        drawing = {.content = *content, .values = values, .images = pictures};

        // A mail that waited since a version that knew no languages has none that is there
        auto written = ansekai::game_mail::write_template(*content, std::ranges::contains(content->languages, language) ? language : content->language, values, names_in(drawing), {.game = game_name, .address = job.from, .link = link});
        Letter letter{.from = job.from, .sender_name = sender_name, .to = item.to, .subject = std::move(written.subject), .text = std::move(written.text), .html = std::move(written.html),
                      .pictures = {}, .token = "", .headers = {}};

        // The button mail apps show beside the sender. Only over https, they take no other link
        if (item.type == "custom" && link.starts_with("https://"))
        {
            letter.headers.emplace_back("List-Unsubscribe", "<" + link + ">");
            letter.headers.emplace_back("List-Unsubscribe-Post", "List-Unsubscribe=One-Click");
        }

        return letter;
    }

    // A mail with a code in the design of the game. The designs and the pictures of a job are read once
    Letter code_mail(Database &database, const Job &job, const std::string &type, const std::string &to, const std::string &sender_name, const std::string &game_name, const std::string &code, bool tr,
                     std::map<std::string, ansekai::game_mail::Template> &looks, const std::shared_ptr<Images> &pictures, Drawing &drawing)
    {
        auto look = looks.find(type);

        if (look == looks.end())
        {
            look = looks.emplace(type, ansekai::game_mail::code_look(database, job.game, type)).first;
        }

        for (const std::string &id : ansekai::game_mail::images_of(look->second))
        {
            if (!pictures->contains(id))
            {
                pictures->merge(ansekai::game_mail::images(database, job.game, {id}));
            }
        }

        drawing = {.content = look->second, .values = {}, .images = pictures};

        return ansekai::game_mail::code_letter(type, job.from, sender_name, to, game_name, code, tr, look->second, names_in(drawing));
    }

    // Which of the mails with codes a test shows, empty is another test
    std::string kind_of(const std::string &params)
    {
        auto kind = ansekai::core::parse_json(params);

        return kind.is_object() && kind.contains("codes") && kind["codes"].is_string() && std::ranges::contains(ansekai::game_mail::kCodeKinds, kind["codes"].get<std::string>()) ? kind["codes"].get<std::string>() : "";
    }

    void drop_mail(Database &database, const std::string &id, const char *stage)
    {
        ansekai::db::Transaction transaction(database, kPatience);

        database.query("UPDATE game_mails SET state = 'failed', stage = $2, done_at = now(), to_address = NULL, ticket_hash = NULL, params = NULL WHERE id = $1::bigint AND state = 'waiting'",
                       {id, stage});
        transaction.commit();
    }

    // The mails that may go out for an account now, taken: from here on they count as tried
    void take(Sender &sender, Database &database, const ansekai::db::Row &row, bool tests_only, Clock::time_point now)
    {
        auto job = std::make_unique<Job>();

        job->test = tests_only;

        job->account = *row[0];
        job->game = *row[1];
        job->owner = *row[2];
        job->from = *row[3];
        job->slow = *row[10] == "t";
        job->saved = *row[13];

        const std::string &sender_name = *row[4];
        auto plan = ansekai::auth::find_plan(*row[11]); // A server without limits gives everybody its own plan
        const std::string &game_name = *row[12];
        int per_day = std::stoi(*row[9]);
        int64_t today = tests_only ? 0 : std::stoll(*database.query("SELECT count(*) FROM game_mails WHERE account_id = $1 AND done_at > now() - interval '1 day' AND state <> 'failed'",
                                                                     {job->account}).front()[0]);
        bool solo = plan && plan->id == "solo";
        std::string whose = solo ? "owner " + job->owner : "game " + job->game;
        int room = solo ? kSoloPace : kPace;

        // How much of the day is left for whom
        bool custom = !tests_only && *row[14] != "t" && today * 100 < static_cast<int64_t>(per_day) * kSharePlayers && sender.paces.left(whose, room, now) > 0;
        bool unproven = !tests_only && today * 100 < static_cast<int64_t>(per_day) * kShareUnproven;
        bool any = !tests_only && today < per_day;
        int most = tests_only || job->slow ? 1 : custom ? std::min(kBatch, sender.paces.left(whose, room, now)) : kBatch;

        auto password = ansekai::game_mail::login_of(job->account, *row[5], std::stoi(*row[6]), *row[7], *row[8]);

        if (!password)
        {
            // Its key file is another one, or the row was changed: no connection is made without a password
            database.query("UPDATE game_mail_accounts SET rest_until = now() + interval '1 hour', last_stage = 'password', last_code = NULL, last_error_at = now() WHERE id = $1", {job->account});
            database.query("UPDATE game_mails SET state = 'failed', stage = 'password', done_at = now(), to_address = NULL WHERE account_id = $1 AND state = 'waiting' AND type = 'test'", {job->account});
            return;
        }

        job->server = {.host = *row[5], .port = static_cast<uint16_t>(std::stoi(*row[6])), .username = *row[7], .password = std::move(*password), .hello = ""};

        auto taken = database.query(std::format("WITH next AS (SELECT id FROM game_mails WHERE account_id = $1 AND state = 'waiting' AND next_at <= now() AND expires_at > now() "
                                                "AND CASE type WHEN 'test' THEN $6::boolean WHEN 'custom' THEN $2::boolean ELSE CASE WHEN proven THEN $4::boolean ELSE $3::boolean END END "
                                                "ORDER BY priority, id LIMIT $5::int FOR UPDATE SKIP LOCKED) "
                                                "UPDATE game_mails m SET attempts = attempts + 1, stage = 'sending', next_at = now() + interval '{} minutes', "
                                                "expires_at = CASE WHEN m.type = 'test' THEN greatest(m.expires_at, now() + interval '4 minutes') ELSE m.expires_at END FROM next WHERE m.id = next.id "
                                                "RETURNING m.id, m.type, m.to_address, m.token, m.attempts, m.locale, m.priority, m.ticket_hash, "
                                                "m.player_id, m.template_id, COALESCE(m.template_version, 0), COALESCE(m.params::text, '{{}}')",
                                                kLeaseMinutes),
                                    {job->account, custom ? "t" : "f", unproven ? "t" : "f", any ? "t" : "f", std::to_string(most), tests_only ? "t" : "f"});

        bool under_way = false;

        try
        {
            std::ranges::sort(taken, [](const auto &one, const auto &other) { return std::pair(std::stoi(*one[6]), std::stoll(*one[0])) < std::pair(std::stoi(*other[6]), std::stoll(*other[0])); });

            auto pictures = std::make_shared<Images>(); // Of the templates of this job
            std::map<std::string, ansekai::game_mail::Template> looks; // Of the mails with codes, by their kinds

            for (const auto &mail : taken)
            {
                Item item{.id = *mail[0], .type = *mail[1], .to = mail[2].value_or(""), .message = "", .draw = {}, .attempts = std::stoi(*mail[4]), .outcome = std::nullopt};

                try
                {
                    Letter letter;
                    Drawing drawing;

                    if (mail[9])
                    {
                        letter = template_letter(database, *job, item, sender_name, game_name, mail[8].value_or(""), *mail[9], std::stoi(*mail[10]), *mail[11], *mail[5], pictures, drawing);
                    }
                    else if (std::string kind = item.type == "test" ? kind_of(*mail[11]) : ""; !kind.empty())
                    {
                        letter = code_mail(database, *job, kind, item.to, sender_name, game_name, "ABCDEFGH", *mail[5] == "tr", looks, pictures, drawing);
                    }
                    else if (item.type == "test")
                    {
                        letter = ansekai::game_mail::test_letter(job->from, sender_name, item.to, game_name, *mail[5] == "tr");
                    }
                    else
                    {
                        // Read now and not when it was asked for: a ticket that was used or closed meanwhile sends nothing
                        auto ticket = database.query("SELECT purpose, address, COALESCE(from_address, '') FROM player_codes WHERE ticket_hash = $1 AND expires_at > now()", {mail[7].value_or("")});

                        if (ticket.empty())
                        {
                            throw NotSent{"late"};
                        }

                        item.to = item.type == "move" ? *ticket.front()[2] : *ticket.front()[1];
                        letter = code_mail(database, *job, item.type, item.to, sender_name, game_name, ansekai::players::codes::code_of(item.type, *mail[7], item.to), *mail[5] == "tr", looks, pictures, drawing);
                    }

                    letter.token = *mail[3];

                    // One that isn't in its form is found out here, where it can be written down. Drawing is for the thread that sends it: this one works for every
                    // game, and the codes of the others don't wait for the pictures of one
                    if (ansekai::game_mail::needs_drawing(drawing.content))
                    {
                        ansekai::game_mail::write_letter(letter);
                        item.draw = [letter, drawing] { return message_of(letter, drawing); };
                    }
                    else
                    {
                        item.message = drawing.images ? message_of(letter, drawing) : ansekai::game_mail::write_letter(letter);
                    }

                    job->items.push_back(std::move(item));

                    if (*mail[1] == "custom")
                    {
                        sender.paces.add(whose, now);
                    }
                }
                catch (const NotSent &why)
                {
                    drop_mail(database, *mail[0], why.stage);
                }
                catch (const std::exception &error)
                {
                    // Not the fault of this mail when the database is away or busy
                    if (auto *trouble = dynamic_cast<const ansekai::db::DatabaseError *>(&error); trouble && trouble->passes())
                    {
                        throw;
                    }

                    // One mail that can't be written stays alone. The line names the mail and never whom it was for
                    std::cerr << "mail " << *mail[0] << " of game " << job->game << " can't be written: " << reason(error) << std::endl;
                    drop_mail(database, *mail[0], "written");
                }
            }

            // Only an order among the accounts, nobody waits for a row that somebody holds because of it
            database.query("UPDATE game_mail_accounts SET served_at = now() WHERE id IN (SELECT id FROM game_mail_accounts WHERE id = $1 FOR NO KEY UPDATE SKIP LOCKED)", {job->account});

            // Its day is full or its minute, it isn't asked again right away
            if (job->items.empty())
            {
                sender.nothing[job->account] = now + kNothing;
                return;
            }

            auto &pool = job->test ? sender.test_pool : job->slow ? sender.slow_pool : sender.fast_pool;
            std::shared_ptr<Job> shared = std::move(job);
            auto test = [] { std::scoped_lock lock(mutex); return test_server; }();
            auto node = ansekai::site::settings()->node_name;
            auto scheme = node.find("://");

            node = scheme == std::string::npos ? node : node.substr(scheme + 3);
            shared->server.hello = node.substr(0, node.find_first_of(":/"));

            // From here on it is on its way and comes back through write_down()
            under_way = true;
            sender.accounts.insert(shared->account);
            sender.of_game[shared->game]++;
            sender.of_owner[shared->owner]++;
            (shared->test ? sender.tests : shared->slow ? sender.slow : sender.fast)++;

            // There are as many places as threads and all of them are counted, so none is refused
            pool.submit([&sender, shared, test]
            {
                send_all(*shared, sender.watch, sender.stopping, test);

                {
                    std::scoped_lock lock(sender.done_mutex);

                    sender.done.push_back(std::make_unique<Job>(std::move(*shared)));
                }

                ansekai::game_mail::wake();
            });
        }
        catch (const std::exception &)
        {
            // All of them are taken already and none is on its way, they go back in the next round
            for (std::size_t place = 0; !under_way && place < taken.size(); place++)
            {
                sender.give_back.push_back(*taken[place][0]);
            }

            throw;
        }
    }

    // How many accounts of a game each plan lets send, as SQL
    std::string places_of_plans()
    {
        std::string text = "CASE u.plan";

        for (const char *plan : {"solo", "studio", "live"})
        {
            text += std::format(" WHEN '{}' THEN {}", plan, ansekai::game_mail::most_accounts(plan));
        }

        return text + std::format(" ELSE {} END", ansekai::game_mail::most_accounts("unlimited"));
    }

    // Accounts with mails that wait, whoever was served longest ago first and codes before everything else. What can't send now is left out by the query: the
    // list has an end, and accounts that stand in front of it for days would hide all the others
    void look_for_mails(Sender &sender, Database &database, bool tests_only)
    {
        auto now = Clock::now();

        std::erase_if(sender.nothing, [now](const auto &entry) { return entry.second <= now; });

        bool fast_full = sender.fast >= static_cast<int>(kFastThreads);
        bool slow_full = sender.slow >= static_cast<int>(kSlowThreads);

        if (tests_only ? sender.tests >= static_cast<int>(kTestThreads) : fast_full && slow_full)
        {
            return;
        }

        std::string busy = array_of(sender.accounts, [](const std::string &account) { return account; });
        std::string later = array_of(sender.nothing, [](const auto &entry) { return entry.first; });
        std::string games = array_of(sender.of_game, [](const auto &entry) { return entry.second >= kOfGame ? entry.first : std::string(); });
        std::string owners = array_of(sender.of_owner, [](const auto &entry) { return entry.second >= kOfOwner ? entry.first : std::string(); });
        std::string locked = array_of(sender.refused, [&sender, now](const auto &entry) { return login_locked(sender, entry.first, now) ? entry.first : std::string(); });
        const char *columns = "a.id, a.game_id, g.owner_id, a.address, a.sender_name, a.host, a.port, a.username, a.password, a.per_day, COALESCE(a.slow_until > now(), false), u.plan, g.name, "
                              "a.updated_at::text, COALESCE(a.texts_rest_until > now(), false)";
        ansekai::db::Rows rows;

        // An account that wasn't tested, that rests or that the plan has no place for only sends a test. The owner stands at the page, so this one starts from the mails
        if (tests_only)
        {
            rows = database.query(std::format("SELECT {} FROM (SELECT DISTINCT m.account_id FROM game_mails m WHERE m.state = 'waiting' AND m.type = 'test' AND m.next_at <= now() "
                                              "AND m.expires_at > now()) w JOIN game_mail_accounts a ON a.id = w.account_id JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id "
                                              "WHERE NOT (a.id = ANY($1::uuid[])) AND NOT (a.id = ANY($2::uuid[])) AND NOT (g.id = ANY($3::uuid[])) AND NOT (g.owner_id = ANY($4::uuid[])) "
                                              "AND NOT (g.owner_id = ANY($5::uuid[])) AND g.deleted_at IS NULL ORDER BY a.served_at NULLS FIRST LIMIT {}",
                                              columns, kCandidates),
                                  {busy, later, games, owners, locked});
        }
        else
        {
            // A login that was refused again and again is guessed no further, an account that signs in fine guesses nothing
            rows = database.query(std::format("SELECT {} FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id "
                                              "CROSS JOIN LATERAL (SELECT min(priority) AS first FROM (SELECT priority FROM game_mails m WHERE m.account_id = a.id AND m.state = 'waiting' "
                                              "AND m.type <> 'test' AND (m.type <> 'custom' OR a.texts_rest_until IS NULL OR a.texts_rest_until <= now()) "
                                              "AND m.next_at <= now() AND m.expires_at > now() ORDER BY priority, id LIMIT 1) one) w "
                                              "WHERE w.first IS NOT NULL AND a.tested_at IS NOT NULL AND (a.rest_until IS NULL OR a.rest_until <= now()) AND NOT " ANSEKAI_GAME_STOPPED("g", "u") " "
                                              "AND NOT (a.id = ANY($1::uuid[])) AND NOT (a.id = ANY($2::uuid[])) AND NOT (g.id = ANY($3::uuid[])) AND NOT (g.owner_id = ANY($4::uuid[])) "
                                              "AND NOT (g.owner_id = ANY($5::uuid[]) AND COALESCE(a.last_stage, '') = 'login') AND g.deleted_at IS NULL "
                                              "AND NOT (COALESCE(a.slow_until > now(), false) AND $6::boolean) AND (COALESCE(a.slow_until > now(), false) OR NOT $7::boolean) "
                                              "AND (SELECT count(*) FROM game_mail_accounts b WHERE b.game_id = a.game_id AND "
                                              "(b.is_main > a.is_main OR (b.is_main = a.is_main AND (b.created_at, b.id) < (a.created_at, a.id)))) < {} "
                                              "ORDER BY w.first, a.served_at NULLS FIRST LIMIT {}",
                                              columns, places_of_plans(), kCandidates),
                                  {busy, later, games, owners, locked, slow_full ? "t" : "f", fast_full ? "t" : "f"});
        }

        for (const auto &row : rows)
        {
            bool slow = *row[10] == "t";
            const std::string &account = *row[0];
            const std::string &game = *row[1];
            const std::string &owner = *row[2];

            if (tests_only ? sender.tests >= static_cast<int>(kTestThreads) : slow ? sender.slow >= static_cast<int>(kSlowThreads) : sender.fast >= static_cast<int>(kFastThreads))
            {
                continue;
            }

            // Another account of the same game or customer was taken in this round
            if (sender.of_game[game] >= kOfGame || sender.of_owner[owner] >= kOfOwner)
            {
                continue;
            }

            // Asked again after a while, the ones behind it have their turn meanwhile
            if (ansekai::core::crashes::resting(game, owner))
            {
                sender.nothing[account] = now + kNothing;
                continue;
            }

            try
            {
                take(sender, database, row, tests_only, now);
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                // Asked again later either way. A database that is away or slow ends the round, anything else is about this account alone
                sender.nothing[account] = now + kNothing;

                if (error.passes())
                {
                    throw;
                }

                std::cerr << "mails of game " << game << " wait: " << reason(error) << std::endl;
            }
        }

        std::erase_if(sender.of_game, [](const auto &entry) { return entry.second == 0; });
        std::erase_if(sender.of_owner, [](const auto &entry) { return entry.second == 0; });
    }

    // Mails that were taken when the database went away: they weren't tried
    void give_back(Sender &sender, Database &database)
    {
        if (sender.give_back.empty())
        {
            return;
        }

        std::string ids = array_of(sender.give_back, [](const std::string &id) { return id; });

        database.query("UPDATE game_mails SET attempts = greatest(attempts - 1, 0), stage = NULL, next_at = now() WHERE id = ANY($1::bigint[]) AND state = 'waiting'", {ids});
        never_left(database, ids);
        sender.give_back.clear();
    }

    // A result that can't be written down, however often it is tried. It keeps nobody else back, and what may have arrived never goes out again
    void give_up(Database &database, const Job &job, const std::exception &error)
    {
        std::cerr << "mails of game " << job.game << " can't be written down: " << reason(error) << std::endl;

        try
        {
            ansekai::db::Transaction transaction(database, kPatience);

            database.query("UPDATE game_mails SET state = 'unsure', stage = 'written', done_at = now(), to_address = NULL, ticket_hash = NULL, params = NULL WHERE id = ANY($1::bigint[]) "
                           "AND state = 'waiting'",
                           {array_of(job.items, [](const Item &item) { return item.outcome && (item.outcome->stage == Stage::Sent || item.outcome->unsure) ? item.id : std::string(); })});
            transaction.commit();
        }
        catch (const std::exception &)
        {
            // Said above already, the mails come again after their time
        }
    }

    void write_down(Sender &sender, Database &database)
    {
        std::vector<std::unique_ptr<Job>> done;

        {
            std::scoped_lock lock(sender.done_mutex);

            done.swap(sender.done);
        }

        // Kept for the next round, else a mail that arrived would go out again
        auto keep = [&sender](std::unique_ptr<Job> &job)
        {
            std::scoped_lock lock(sender.done_mutex);

            sender.done.push_back(std::move(job));
        };

        for (std::size_t place = 0; place < done.size(); place++)
        {
            auto &job = done[place];

            try
            {
                settle(sender, database, *job);
            }
            catch (const ansekai::db::DatabaseError &error)
            {
                if (error.unavailable())
                {
                    std::for_each(done.begin() + static_cast<std::ptrdiff_t>(place), done.end(), keep);
                    throw;
                }

                // Somebody holds a row of it: the ones behind it don't wait for that
                if (error.passes())
                {
                    keep(job);
                    continue;
                }

                give_up(database, *job, error);
            }
            catch (const std::exception &error)
            {
                give_up(database, *job, error);
            }

            sender.accounts.erase(job->account);
            sender.of_game[job->game]--;
            sender.of_owner[job->owner]--;
            (job->test ? sender.tests : job->slow ? sender.slow : sender.fast)--;
        }
    }

    // Mails nobody wants any more, and what was only kept to count it
    void clean(Database &database)
    {
        // Tickets of codes are kept for a day after they ran out, how many a player got is counted from them
        database.query("DELETE FROM player_codes WHERE ticket_hash IN (SELECT ticket_hash FROM player_codes WHERE created_at < now() - interval '1 day' ORDER BY created_at LIMIT 1000)");
        database.query("UPDATE game_mails SET state = 'failed', stage = 'late', done_at = now(), to_address = NULL, ticket_hash = NULL, params = NULL "
                       "WHERE id IN (SELECT id FROM game_mails WHERE state = 'waiting' AND expires_at <= now() AND next_at <= now() LIMIT 1000)");

        // Until there is nothing old left, but no longer than the next minute. Mails with a key stay a month: that long the same key sends nothing twice
        for (const char *old : {"created_at < now() - interval '30 days'", "created_at < now() - interval '7 days' AND dedupe_key IS NULL AND state <> 'waiting'"})
        {
            for (int round = 0; round < kCleanRounds; round++)
            {
                auto gone = database.query(std::format("WITH gone AS (DELETE FROM game_mails WHERE id IN (SELECT id FROM game_mails WHERE {} ORDER BY created_at LIMIT {}) RETURNING 1) "
                                                       "SELECT count(*) FROM gone",
                                                       old, kCleanAtOnce));

                if (std::stoi(*gone.front()[0]) < kCleanAtOnce)
                {
                    break;
                }
            }
        }

        // Two years after the last mail with it nobody looks for a link any more, what the player said stays
        database.query("DELETE FROM mail_links WHERE key IN (SELECT key FROM mail_links WHERE sent_at < now() - interval '2 years' ORDER BY sent_at LIMIT 1000)");
        ansekai::game_mail::clean_templates(database);
    }
} // namespace

/**
 * Read the test server
 */
void ansekai::game_mail::configure(const core::Config &config)
{
    auto test = read_test_server(config.mail_test_server);

    set_site(config.public_url);

    if (test)
    {
        std::cerr << "ANSEKAI_MAIL_TEST is set: mails of games to " << test->host << " go to " << test->address << ":" << test->port << " on this machine" << std::endl;
    }

    std::scoped_lock lock(mutex);

    test_server = std::move(test);
}

/**
 * Put a test in line
 */
std::optional<int64_t> ansekai::game_mail::add_test(Database &database, const std::string &game_id, const std::string &account_id, const std::string &to, const std::string &language,
                                                   const std::string &template_id, const std::string &codes)
{
    db::Transaction transaction(database);
    db::line_up(database, "game mail " + game_id);

    // One at a time, whoever presses twice waits for the first
    auto rows = database.query("INSERT INTO game_mails (game_id, account_id, type, priority, proven, to_address, locale, token, template_id, template_version, params, expires_at) "
                               "SELECT a.game_id, a.id, 'test', 0, true, $3, $4, $5, t.id, t.version, NULLIF($7, '')::jsonb, now() + interval '2 minutes' FROM game_mail_accounts a "
                               "LEFT JOIN mail_templates t ON t.game_id = a.game_id AND t.id = NULLIF($6, '')::uuid WHERE a.id = $2 AND a.game_id = $1 "
                               "AND NOT EXISTS (SELECT 1 FROM game_mails m WHERE m.account_id = a.id AND m.type = 'test' AND m.state = 'waiting' AND m.expires_at > now()) RETURNING id",
                               {game_id, account_id, to, language.empty() ? "en" : language, ansekai::auth::random_token(16), template_id, codes.empty() ? "" : json{{"codes", codes}}.dump()});

    if (rows.empty())
    {
        return std::nullopt;
    }

    transaction.commit();
    wake();

    return std::stoll(*rows.front()[0]);
}

/**
 * The account for the codes of a game
 */
std::optional<std::string> ansekai::game_mail::code_account(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT a.id, u.plan FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id WHERE a.game_id = $1 AND a.is_main "
                               "AND a.tested_at IS NOT NULL AND a.password <> '' AND (a.rest_until IS NULL OR a.rest_until < now() + interval '10 minutes')",
                               {game_id});

    return rows.empty() || most_accounts(*rows.front()[1]) < 1 ? std::nullopt : rows.front()[0];
}

/**
 * Put the mail with a code in line
 */
void ansekai::game_mail::add_code(Database &database, const std::string &account_id, const std::string &game_id, const std::string &player_id, const std::string &type,
                                  const std::string &ticket_hash, const std::string &locale, bool proven, int minutes)
{
    // Half of its life is for the way, a code that comes later is only a riddle in the inbox
    database.query("INSERT INTO game_mails (game_id, account_id, player_id, type, priority, proven, ticket_hash, locale, token, expires_at) "
                   "SELECT $1, a.id, $3, $4, 0, $5, $6, $7, $8, now() + $9::int * interval '1 minute' FROM game_mail_accounts a WHERE a.id = $2 FOR KEY SHARE",
                   {game_id, account_id, player_id, type, proven ? "t" : "f", ticket_hash, locale == "tr" ? "tr" : "en", ansekai::auth::random_token(16), std::to_string(minutes / 2)});
}

/**
 * What became of a test
 */
std::optional<ansekai::game_mail::TestState> ansekai::game_mail::test_state(Database &database, const std::string &game_id, int64_t id)
{
    auto rows = database.query("SELECT CASE WHEN state = 'waiting' AND expires_at <= now() - interval '3 minutes' THEN 'failed' ELSE state END, COALESCE(stage, ''), COALESCE(code, 0) "
                               "FROM game_mails WHERE id = $1::bigint AND game_id = $2 AND type = 'test'",
                               {std::to_string(id), game_id});

    return rows.empty() ? std::nullopt : std::optional(TestState{*rows.front()[0], *rows.front()[1], std::stoi(*rows.front()[2])});
}

/**
 * Let the sender look
 */
void ansekai::game_mail::wake()
{
    {
        std::scoped_lock lock(mutex);

        looks = true;
    }

    changed.notify_all();
}

/**
 * Send the mails of games
 */
void ansekai::game_mail::run(std::stop_token stop)
{
    // Not on the stack: when a thread still talks to a mail server after all the time below, it is left alone with what it uses
    auto held = std::make_unique<Sender>();
    Sender &sender = *held;

    // Its own thread, so a database that hangs doesn't stop the clock of the sockets
    std::jthread clock([&sender](std::stop_token end)
    {
        std::mutex wait_mutex;
        std::condition_variable_any wait;
        std::unique_lock lock(wait_mutex);

        while (!wait.wait_for(lock, end, kRound, [] { return false; }) && !end.stop_requested())
        {
            sender.watch.look(Clock::now());
        }
    });

    // And the cleaning: however long the database takes for it, no mail waits for that
    std::jthread cleaner([](std::stop_token end)
    {
        std::mutex wait_mutex;
        std::condition_variable_any wait;
        std::unique_lock lock(wait_mutex);

        while (!wait.wait_for(lock, end, kCleanEvery, [] { return false; }) && !end.stop_requested())
        {
            try
            {
                clean(db::thread_connection());
            }
            catch (const std::exception &error)
            {
                std::cerr << "cleaning the mails of games failed: " << reason(error) << std::endl;
            }
        }
    });

    auto cleaned = Clock::now();

    while (!stop.stop_requested())
    {
        try
        {
            auto &database = db::thread_connection();

            write_down(sender, database);
            give_back(sender, database);
            look_for_mails(sender, database, true);
            look_for_mails(sender, database, false);

            if (Clock::now() - cleaned >= kCleanEvery)
            {
                cleaned = Clock::now();
                sender.paces.clean(cleaned);
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "mails of games failed: " << reason(error) << std::endl;
        }

        std::unique_lock lock(mutex);

        changed.wait_for(lock, stop, kRound, [] { return looks; });
        looks = false;
    }

    // What is on its way gets a moment and is written down, the rest waits in its rows for the next start
    auto wait = [&sender](std::chrono::seconds most)
    {
        for (auto until = Clock::now() + most; !sender.accounts.empty() && Clock::now() < until; std::this_thread::sleep_for(std::chrono::milliseconds(50)))
        {
            try
            {
                write_down(sender, db::thread_connection());
                give_back(sender, db::thread_connection());
            }
            catch (const std::exception &)
            {
                // Mails that were taken come again after their time
            }
        }
    };

    sender.stopping = true;
    wait(kLastMails);
    sender.watch.end();
    wait(std::chrono::seconds(3));
    clock.request_stop();
    cleaner.request_stop();
    clock.join();
    cleaner.join();

    if (!sender.accounts.empty())
    {
        held.release();
    }
}
