#include "ansekai/game_mail/accounts.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/game_mail/forms.hpp"
#include "ansekai/game_mail/ready.hpp"
#include "ansekai/site/secrets.hpp"
#include "ansekai/site/site.hpp"
#include "ansekai/wire/wire.hpp"

#include <algorithm>
#include <array>
#include <string_view>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Account;
using ansekai::game_mail::AccountForm;

/**
 * Constants
 */
constexpr int kMostAccounts = 100; // Of a game whose plan has no limit
constexpr std::size_t kMaxLogin = 256;
constexpr std::size_t kMaxSenderName = 60;
constexpr int kMaxPerDay = 10000000;
constexpr std::array<int, 3> kPorts{465, 587, 2525};

namespace
{
    // What is locked is a text of this server and never what a customer typed alone: a password that looks like a locked secret of somebody else would come
    // back opened, on the way to a server of the customer. The server it is for is in it, so a row that was changed can't take the password elsewhere
    std::string locked_text(const std::string &id, const std::string &host, int port, const std::string &username, const std::string &password)
    {
        return "game mail\n" + id + "\n" + host + "\n" + std::to_string(port) + "\n" + username + "\n" + password;
    }

    // A name or a password for a login: any sign but the ones that end a line
    bool valid_login(const std::string &text)
    {
        return !text.empty() && text.size() <= kMaxLogin && ansekai::wire::utf8(text) &&
               std::ranges::none_of(text, [](char sign) { return static_cast<unsigned char>(sign) < 0x20 || sign == 0x7f; });
    }

    std::string small_letters(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](char sign) { return sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign + 32) : sign; });

        return text;
    }

    std::string host_of(std::string name)
    {
        auto scheme = name.find("://");

        name = scheme == std::string::npos ? name : name.substr(scheme + 3);

        return small_letters(name.substr(0, name.find_first_of(":/")));
    }

    // Nobody sends as this site: a sender below the name of a server of the network is refused whatever the mail server would take
    bool of_the_site(Database &database, const std::string &address)
    {
        std::string domain = address.substr(address.find('@') + 1);
        std::vector<std::string> names{host_of(ansekai::site::settings()->node_name)};

        for (const auto &row : database.query("SELECT name FROM network_members"))
        {
            names.push_back(host_of(*row[0]));
        }

        return std::ranges::any_of(names, [&domain](const std::string &name) { return !name.empty() && (domain == name || domain.ends_with("." + name)); });
    }

    // Everything that counts the accounts of a game or moves its main one waits here for the others
    void one_at_a_time(Database &database, const std::string &game_id)
    {
        ansekai::db::line_up(database, "game mail " + game_id);
    }

    std::string text(const std::optional<std::string> &value)
    {
        return value.value_or("");
    }
} // namespace

/**
 * How many accounts a plan has for a game
 */
int ansekai::game_mail::most_accounts(const std::string &plan)
{
    auto found = ansekai::auth::find_plan(plan);

    return found ? std::min(found->mail_accounts.value_or(kMostAccounts), kMostAccounts) : 0;
}

/**
 * The accounts of a game
 */
std::vector<Account> ansekai::game_mail::accounts(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT a.id, a.address, a.sender_name, a.host, a.port, a.username, a.per_day, a.is_main, a.tested_at IS NOT NULL, "
                               "CASE WHEN a.rest_until > now() THEN to_char(a.rest_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') END, a.last_stage, a.last_code, "
                               "to_char(a.last_error_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char(a.last_sent_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                               "(SELECT count(*) FROM game_mails m WHERE m.account_id = a.id AND m.done_at > now() - interval '1 day' AND m.state <> 'failed'), "
                               "(SELECT count(*) FROM game_mails m WHERE m.account_id = a.id AND m.state = 'waiting'), u.plan, a.kind, a.reply_to, "
                               "CASE WHEN a.texts_rest_until > now() THEN to_char(a.texts_rest_until AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') END "
                               "FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id "
                               "WHERE a.game_id = $1 ORDER BY a.is_main DESC, a.created_at, a.id",
                               {game_id});
    std::vector<Account> found;
    int own = 0; // An address of ours takes no place of the plan

    for (const auto &row : rows)
    {
        bool ready = *row[17] == "ready";

        found.push_back({.id = *row[0], .address = *row[1], .sender_name = *row[2], .host = *row[3], .port = std::stoi(*row[4]), .username = *row[5], .per_day = std::stoi(*row[6]),
                         .main = *row[7] == "t", .tested = *row[8] == "t", .over_plan = !ready && own >= most_accounts(*row[16]), .rest_until = text(row[9]),
                         .last_stage = text(row[10]), .last_code = row[11] ? std::stoi(*row[11]) : 0, .last_error_at = text(row[12]), .last_sent_at = text(row[13]),
                         .sent_today = std::stoll(*row[14]), .waiting = std::stoll(*row[15]), .ready = ready, .reply_to = *row[18], .texts_rest_until = text(row[19])});
        own += ready ? 0 : 1;
    }

    return found;
}

/**
 * Save an account
 */
std::string ansekai::game_mail::save_account(Database &database, const std::string &game_id, AccountForm &form)
{
    form.address = small_letters(form.address);
    form.host = small_letters(form.host);

    auto name = clean_name(form.sender_name, kMaxSenderName);

    if (!strict_address(form.address))
    {
        return "invalid_address";
    }

    if (!name)
    {
        return "invalid_sender_name";
    }

    if (!valid_host(form.host))
    {
        return "invalid_host";
    }

    if (!std::ranges::contains(kPorts, form.port))
    {
        return "invalid_port";
    }

    if (!valid_login(form.username) || (!form.password.empty() && !valid_login(form.password)))
    {
        return "invalid_login";
    }

    if (form.per_day < 1 || form.per_day > kMaxPerDay)
    {
        return "invalid_per_day";
    }

    // Without a key file the password would lie in the database as it is
    if (ansekai::site::secrets::derived("game mail").empty())
    {
        return "no_key_file";
    }

    if (of_the_site(database, form.address) || below_ours(form.address))
    {
        return "address_of_site";
    }

    ansekai::db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    bool fresh = form.id.empty();
    auto before = fresh ? ansekai::db::Rows{} : database.query("SELECT address, host, port, username FROM game_mail_accounts WHERE id = $1 AND game_id = $2 AND kind = 'own'", {form.id, game_id});

    if (!fresh && before.empty())
    {
        return "account_not_found";
    }

    if (!database.query("SELECT 1 FROM game_mail_accounts WHERE game_id = $1 AND address = $2 AND ($3 = '' OR id::text <> $3)", {game_id, form.address, form.id}).empty())
    {
        return "address_taken";
    }

    if (fresh)
    {
        auto count = database.query("SELECT (SELECT count(*) FROM game_mail_accounts WHERE game_id = g.id AND kind = 'own'), u.plan, "
                                    "EXISTS (SELECT 1 FROM game_mail_accounts WHERE game_id = g.id AND is_main) FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1",
                                    {game_id});

        if (count.empty())
        {
            return "game_not_found";
        }

        if (std::stoll(*count.front()[0]) >= most_accounts(*count.front()[1]))
        {
            return "too_many_accounts";
        }

        if (form.password.empty())
        {
            return "password_needed";
        }

        form.id = *database.query("SELECT gen_random_uuid()").front()[0];

        std::string sealed = ansekai::site::secrets::seal(locked_text(form.id, form.host, form.port, form.username, form.password));
        bool main = *count.front()[2] == "f";

        // One of ours that does the work without being the main one, since its plan got better, keeps it: a new account has no test yet and sends nothing
        if (auto sends = main ? sending_account(database, game_id) : std::nullopt; sends && sends->ready)
        {
            database.query("UPDATE game_mail_accounts SET is_main = true WHERE id = $1", {sends->id});
            main = false;
        }

        database.query("INSERT INTO game_mail_accounts (id, game_id, address, sender_name, host, port, username, password, per_day, is_main) "
                       "VALUES ($1, $2, $3, $4, $5, $6::int, $7, $8, $9::int, $10)",
                       {form.id, game_id, form.address, *name, form.host, std::to_string(form.port), form.username, sealed, std::to_string(form.per_day), main ? "t" : "f"});
        transaction.commit();

        return "";
    }

    const auto &old = before.front();
    bool moved = *old[1] != form.host || *old[2] != std::to_string(form.port) || *old[3] != form.username;

    // Whoever holds the session of the owner for a moment could point the account at an own server and read the password there
    if (moved && form.password.empty())
    {
        return "password_needed";
    }

    bool again = moved || !form.password.empty() || *old[0] != form.address;

    database.query("UPDATE game_mail_accounts SET address = $3, sender_name = $4, host = $5, port = $6::int, username = $7, per_day = $8::int, updated_at = now(), "
                   "tested_at = CASE WHEN $9::boolean THEN NULL ELSE tested_at END, rest_until = CASE WHEN $9::boolean THEN NULL ELSE rest_until END, rests = CASE WHEN $9::boolean THEN 0 ELSE rests END, "
                   "texts_refused = 0, texts_rest_until = NULL, last_stage = CASE WHEN $9::boolean THEN NULL ELSE last_stage END, last_code = CASE WHEN $9::boolean THEN NULL ELSE last_code END, "
                   "slow_until = CASE WHEN $9::boolean THEN 'infinity' ELSE slow_until END WHERE id = $1 AND game_id = $2",
                   {form.id, game_id, form.address, *name, form.host, std::to_string(form.port), form.username, std::to_string(form.per_day), again ? "t" : "f"});

    if (!form.password.empty())
    {
        database.query("UPDATE game_mail_accounts SET password = $2 WHERE id = $1",
                       {form.id, ansekai::site::secrets::seal(locked_text(form.id, form.host, form.port, form.username, form.password))});
    }

    transaction.commit();

    return "";
}

/**
 * Remove an account
 */
bool ansekai::game_mail::delete_account(Database &database, const std::string &game_id, const std::string &id)
{
    ansekai::db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    // First, so that nobody puts a mail in line for it after this
    auto gone = database.query("DELETE FROM game_mail_accounts WHERE id = $1 AND game_id = $2 RETURNING is_main", {id, game_id});

    if (gone.empty())
    {
        return false;
    }

    // The ones that wait have nobody to send them any more. One that is on its way may still arrive: it keeps its key, and what became of it is written down later.
    // The others stay as they are, what went out counts on
    database.query("UPDATE game_mails SET state = CASE WHEN stage = 'sending' THEN 'unsure' ELSE 'failed' END, stage = 'account', done_at = now(), to_address = NULL, ticket_hash = NULL, "
                   "params = NULL WHERE account_id = $1 AND state = 'waiting'",
                   {id});

    if (*gone.front()[0] == "t")
    {
        database.query("UPDATE game_mail_accounts SET is_main = true WHERE id = (SELECT id FROM game_mail_accounts WHERE game_id = $1 "
                       "ORDER BY tested_at IS NULL, created_at, id LIMIT 1)",
                       {game_id});
    }

    transaction.commit();

    return true;
}

/**
 * Make an account the main one
 */
std::string ansekai::game_mail::make_main(Database &database, const std::string &game_id, const std::string &id)
{
    ansekai::db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    auto rows = database.query(std::string("SELECT a.kind, ") + kStandingColumns + " FROM game_mail_accounts a JOIN games g ON g.id = a.game_id JOIN users u ON u.id = g.owner_id WHERE a.id = $1 AND a.game_id = $2",
                               {id, game_id});

    if (rows.empty())
    {
        return "account_not_found";
    }

    // On a plan that only sends tests the codes of the players would go nowhere
    if (*rows.front()[0] == "ready" && mail_day(standing_from(rows.front(), 1)) == 0)
    {
        return "only_tests";
    }

    database.query("UPDATE game_mail_accounts SET is_main = false WHERE game_id = $1 AND is_main", {game_id});
    database.query("UPDATE game_mail_accounts SET is_main = true WHERE id = $1", {id});
    transaction.commit();

    return "";
}

/**
 * Forget the logins of a game
 */
void ansekai::game_mail::forget_logins(Database &database, const std::string &game_id)
{
    database.query("UPDATE game_mail_accounts SET password = '', tested_at = NULL WHERE game_id = $1", {game_id});
}

/**
 * Open the password of an account
 */
std::optional<std::string> ansekai::game_mail::login_of(const std::string &account_id, const std::string &host, int port, const std::string &username, const std::string &sealed)
{
    std::string opened = sealed.empty() ? "" : ansekai::site::secrets::open(sealed);
    std::string front = locked_text(account_id, host, port, username, "");

    if (opened == sealed || !opened.starts_with(front) || opened.size() == front.size())
    {
        return std::nullopt;
    }

    return opened.substr(front.size());
}
