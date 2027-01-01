#include "ansekai/office/tables.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <ranges>

/**
 * Usings
 */
using ansekai::office::Back;
using ansekai::office::Belongs;
using ansekai::office::Column;
using ansekai::office::Kept;
using ansekai::office::Table;

/**
 * The tables
 */
constexpr auto kTables = std::to_array<Table>({
    // The site, typed by the admin. The columns apart are this server's own or change by themselves
    {"site_settings", Belongs::Both, Kept::Rows, Back::Changes, "id",
     "setup_done role node_name region life certificate member_secret member_private member_public gossip_incarnation status_checked_at aws_costs_checked_at "
     "aws_costs_problem ready_mail_checked_at ready_mail_checked_for ready_mail_strangers_at ready_mail_counts_from",
     "ticket_private network_secret gossip_key scylla_password alerts admin_path", "network_id ticket_public payments_enabled paddle_environment unlimited"},
    {"plans", Belongs::Both, Kept::Rows, Back::Rows, "id"},
    {"docs", Belongs::Main, Kept::Rows, Back::Rows, "id"},
    {"incidents", Belongs::Main, Kept::Rows, Back::Rows, "id"},
    {"servers", Belongs::Main, Kept::Rows, Back::Rows, "id"},

    // Accounts. Each save of a player moves storage_bytes, each wrong code a counter, and neither is anybody's to take back. A password, a second step, a
    // code of access and the mark of an admin never go back to what they were: who had them then may be the one they were taken from
    {"users", Belongs::Both, Kept::Rows, Back::Rows, "id",
     "storage_bytes file_bytes avatar avatar_type avatar_at totp_last_step second_factor_fails second_factor_fails_since admin_fails admin_fails_since jams_unsettled",
     "password_hash totp_secret totp_pending", "is_admin access_epoch account_revision"},
    {"identities", Belongs::Main, Kept::Rows, Back::Rows, "provider provider_user_id"},
    {"pre_registrations", Belongs::Main, Kept::Rows, Back::Rows, "id", "", "password_hash"},
    {"terms_acceptances", Belongs::Main, Kept::Rows, Back::Rows, "id"},
    {"plan_history", Belongs::Both, Kept::Rows, Back::Money, "user_id plan since"},
    {"plan_requests", Belongs::Main, Kept::Rows, Back::Rows, "id"},
    {"mail_limit_requests", Belongs::Main, Kept::Rows, Back::Rows, "user_id"},
    {"games", Belongs::Both, Kept::Rows, Back::Rows, "id", "purged_at sdks", "", "owner_id api_key home state deleted_at locked_at home_stopped"},

    // Money
    {"billing_customers", Belongs::Main, Kept::Rows, Back::Money, "user_id environment"},
    {"billing_subscriptions", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"billing_events", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"billing_transactions", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"billing_adjustments", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"overage_charges", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"overage_weeks", Belongs::Main, Kept::Rows, Back::Money, "user_id"},
    {"overage_floors", Belongs::Main, Kept::Rows, Back::Money, "user_id month"},
    {"overage_use", Belongs::Main, Kept::Gone, Back::Money, "user_id month server"},
    {"billing_servers", Belongs::Main, Kept::Gone, Back::Money, "server"},
    {"billing_spans", Belongs::Main, Kept::Gone, Back::Money, "id"},
    {"usage_left", Belongs::Main, Kept::Rows, Back::Money, "account kind server"},
    {"balance_topups", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"balance_entries", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"plan_gifts", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"usage_charges", Belongs::Main, Kept::Rows, Back::Money, "user_id month"},

    // Game jams. The code of one that got a new one opens nothing any more. A gift that begins again gives a plan or money
    {"jams", Belongs::Main, Kept::Rows, Back::Rows, "id", "logo logo_type logo_at", "code"},
    {"jam_members", Belongs::Main, Kept::Rows, Back::Rows, "jam_id user_id"},
    {"jam_gifts", Belongs::Main, Kept::Rows, Back::Money, "id"},
    {"jam_gift_people", Belongs::Main, Kept::Rows, Back::Money, "gift_id user_id"},

    // Names of mail addresses for good, and people who want no more mails
    {"ready_names", Belongs::Main, Kept::Rows, Back::Rows, "name"},
    {"ready_blocked", Belongs::Main, Kept::Rows, Back::Rows, "to_key owner_id reason"},

    // Servers of the network. One that was taken out never comes back this way, it asks for a code like any other
    {"network_members", Belongs::Both, Kept::Rows, Back::No, "name", "status last_seen gossip_port addresses", "secret"},
    {"network_removed", Belongs::Both, Kept::Rows, Back::Rows, "name"},
    {"network_forgotten", Belongs::Both, Kept::Rows, Back::Rows, "member_key"},

    // What lets somebody in, and what somebody took back: a session, a code, a key or a permission that ended must never open anything again
    {"sessions"},
    {"login_devices"},
    {"email_codes"},
    {"second_factor_tickets"},
    {"recovery_codes"},
    {"admin_confirms"},
    {"oauth_clients"},
    {"oauth_requests"},
    {"oauth_grants"},
    {"oauth_codes"},
    {"oauth_tokens"},
    {"deploy_keys"},
    {"user_telegram"},
    {"telegram_codes"},
    {"network_invites"},
    {"mail_testers"},

    // Mails on their way, one that came back would go out twice
    {"mail_outbox"},
    {"ready_mails"},

    // The server writes them by itself and finds or counts them again
    {"account_deliveries"},
    {"aws_costs"},
    {"billing_replays"},
    {"hero_files"},
    {"itch_accounts"},
    {"notices_told"},
    {"overage_notices"},
    {"rollouts"},
    {"rollout_members"},
    {"spend_samples"},
    {"status_days"},
    {"store_listings"},
    {"usage_told"},
    {"usage_apart"},

    // The inside of games. Only the backup of the night brings these back
    {"cheat_logs", Belongs::Game},
    {"content_bundles", Belongs::Game},
    {"content_config", Belongs::Game},
    {"content_settings", Belongs::Game},
    {"content_texts", Belongs::Game},
    {"content_versions", Belongs::Game},
    {"data_leases", Belongs::Game},
    {"game_auth_methods", Belongs::Game},
    {"game_mail_accounts", Belongs::Game},
    {"game_mails", Belongs::Game},
    {"game_modules", Belongs::Game},
    {"game_storage", Belongs::Game},
    {"game_tokens", Belongs::Game},
    {"google_tokens_used", Belongs::Game},
    {"loop_logs", Belongs::Game},
    {"loop_usage", Belongs::Game},
    {"loop_versions", Belongs::Game},
    {"loops", Belongs::Game},
    {"mail_code_designs", Belongs::Game},
    {"mail_images", Belongs::Game},
    {"mail_links", Belongs::Game},
    {"mail_looks", Belongs::Game},
    {"mail_refusals", Belongs::Game},
    {"mail_template_names", Belongs::Game},
    {"mail_template_versions", Belongs::Game},
    {"mail_templates", Belongs::Game},
    {"mail_usage", Belongs::Game},
    {"metric_games", Belongs::Game},
    {"player_codes", Belongs::Game},
    {"player_data", Belongs::Game},
    {"player_sessions", Belongs::Game},
    {"players", Belongs::Game},
    {"plugin_handlers", Belongs::Game},
    {"plugin_logs", Belongs::Game},
    {"plugin_usage", Belongs::Game},
    {"plugin_versions", Belongs::Game},
    {"plugins", Belongs::Game},
    {"realtime_changes", Belongs::Game},
    {"realtime_games", Belongs::Game},
    {"realtime_nodes", Belongs::Game},
    {"realtime_usage", Belongs::Game},
    {"room_logs", Belongs::Game},
    {"room_players", Belongs::Game},
    {"room_template_versions", Belongs::Game},
    {"room_templates", Belongs::Game},
    {"room_writes", Belongs::Game},
    {"rooms", Belongs::Game},
    {"storage_files", Belongs::Game},
    {"storage_folders", Belongs::Game},
    {"storage_trash", Belongs::Game},
    {"storage_usage", Belongs::Game},
    {"usage_days", Belongs::Game},
    {"world_versions", Belongs::Game},
    {"worlds", Belongs::Game},

    {"metric_server", Belongs::Server},
    {"schema_migrations", Belongs::Server},
});

namespace
{
    bool on_list(std::string_view list, std::string_view word)
    {
        return std::ranges::contains(list | std::views::split(' '), word, [](auto part) { return std::string_view(part); });
    }

    std::string hash_of(const std::string &text)
    {
        return "'sha256:' || encode(sha256(convert_to((" + text + ")::text, 'UTF8')), 'hex')";
    }

    // INSERT INTO office.log_fresh for the rows of one source, all of them new or all of them gone
    std::string whole_rows(const Table &table, const std::vector<Column> &columns, const std::string &source, bool gone)
    {
        std::string kept;

        // What a row that goes needs for its way back and nobody may read before that
        for (const std::string &name : gone && table.back != Back::Changes && table.back != Back::No ? ansekai::office::words_of(table.marked) : std::vector<std::string>())
        {
            kept += std::format("{}'{}', r.{}", kept.empty() ? "" : ", ", name, ansekai::office::quoted(name));
        }

        return std::format("INSERT INTO office.log_fresh (name, op, key, {}{}) SELECT '{}', '{}', {}, to_jsonb(x){} FROM {} r CROSS JOIN LATERAL (SELECT {}) x;",
                           gone ? "was" : "now", kept.empty() ? "" : ", kept", table.name, gone ? 'd' : 'i', ansekai::office::key_of(table, "x"),
                           kept.empty() ? "" : ", jsonb_build_object(" + kept + ")", source, ansekai::office::row_of(table, columns, "r"));
    }

    // The columns that changed between the rows o.row and n.row, what they were and what they are. Nothing when none did
    constexpr const char *kChanged = "CROSS JOIN LATERAL (SELECT jsonb_object_agg(e.key, o.row -> e.key) AS was, jsonb_object_agg(e.key, e.value) AS now "
                                     "FROM jsonb_each(n.row) e WHERE (o.row -> e.key) IS DISTINCT FROM e.value) c";

    // Rows before and after a change, side by side. A row that got another key is one that went and one that came. A table with columns apart has them one at a
    // time, out of OLD and NEW: only a trigger for each row can name the columns it looks at, and one that isn't called costs nothing
    std::string changed_rows(const Table &table, const std::vector<Column> &columns, bool by_row)
    {
        std::string key = ansekai::office::key_of(table, "x");
        auto side = [&](const char *rows, const char *row)
        {
            return by_row ? std::format("(SELECT {} AS key, to_jsonb(x) AS row FROM (SELECT {}) x)", key, ansekai::office::row_of(table, columns, row))
                          : std::format("(SELECT {} AS key, to_jsonb(x) AS row FROM {} r CROSS JOIN LATERAL (SELECT {}) x)", key, rows, ansekai::office::row_of(table, columns, "r"));
        };

        // Kept apart from the rest, else each row would be made again for each of its columns
        return std::format("WITH o AS MATERIALIZED {1}, n AS MATERIALIZED {2} INSERT INTO office.log_fresh (name, op, key, was, now) "
                           "SELECT '{0}', 'u', n.key, c.was, c.now FROM o JOIN n ON n.key = o.key {3} WHERE c.now IS NOT NULL "
                           "UNION ALL SELECT '{0}', 'd', o.key, o.row, NULL FROM o WHERE NOT EXISTS (SELECT FROM n WHERE n.key = o.key) "
                           "UNION ALL SELECT '{0}', 'i', n.key, NULL, n.row FROM n WHERE NOT EXISTS (SELECT FROM o WHERE o.key = n.key);",
                           table.name, side("old_rows", "OLD"), side("new_rows", "NEW"), kChanged);
    }
} // namespace

/**
 * All of them
 */
std::span<const Table> ansekai::office::tables()
{
    return kTables;
}

/**
 * One by its name
 */
const Table *ansekai::office::table_named(std::string_view name)
{
    auto found = std::ranges::find(kTables, name, &Table::name);

    return found == kTables.end() ? nullptr : &*found;
}

/**
 * The words of a list
 */
std::vector<std::string> ansekai::office::words_of(std::string_view list)
{
    std::vector<std::string> words;

    for (auto part : list | std::views::split(' '))
    {
        if (!part.empty())
        {
            words.emplace_back(std::string_view(part));
        }
    }

    return words;
}

/**
 * A name in quotes
 */
std::string ansekai::office::quoted(std::string_view name)
{
    std::string text = "\"";

    for (char letter : name)
    {
        text += letter == '"' ? "\"\"" : std::string(1, letter);
    }

    return text + '"';
}

/**
 * The columns that go in
 */
std::vector<Column> ansekai::office::kept_columns(const Table &table, const std::vector<Column> &all)
{
    std::vector<Column> columns;

    std::ranges::copy_if(all, std::back_inserter(columns), [&](const Column &column) { return !on_list(table.apart, column.name); });

    return columns;
}

/**
 * A row as SQL
 */
std::string ansekai::office::row_of(const Table &table, const std::vector<Column> &columns, std::string_view alias)
{
    std::string list;

    for (const Column &column : columns)
    {
        std::string value = std::format("{}.{}", alias, quoted(column.name));

        if (on_list(table.marked, column.name))
        {
            value = hash_of(value);
        }
        else if (column.type == "timestamp with time zone")
        {
            value += " AT TIME ZONE 'UTC'";
        }
        else if (column.type == "bytea")
        {
            value = "encode(" + value + ", 'hex')";
        }

        list += std::format("{}{} AS {}", list.empty() ? "" : ", ", value, quoted(column.name));
    }

    return list;
}

/**
 * The key of a row as SQL
 */
std::string ansekai::office::key_of(const Table &table, std::string_view alias)
{
    std::string list;

    for (const std::string &name : words_of(table.key))
    {
        list += std::format("{}'{}', {}.{}", list.empty() ? "" : ", ", name, alias, quoted(name));
    }

    return "jsonb_build_object(" + list + ")";
}

/**
 * The names of the triggers
 */
std::vector<std::string> ansekai::office::trigger_names(const Table &table)
{
    if (table.kept == Kept::Rows)
    {
        return {"office_log_insert", "office_log_update", "office_log_delete", "office_log_truncate"};
    }

    return table.kept == Kept::Gone ? std::vector<std::string>{"office_log_delete", "office_log_truncate"} : std::vector<std::string>();
}

/**
 * The function and the triggers of a table
 */
std::vector<std::string> ansekai::office::trigger_sql(const Table &table, const std::vector<Column> &columns)
{
    bool by_row = !table.apart.empty();
    std::string function = "office.log_of_" + std::string(table.name);
    std::string place = "public." + quoted(table.name);
    std::string looked_at;

    for (const Column &column : columns)
    {
        looked_at += (looked_at.empty() ? "" : ", ") + quoted(column.name);
    }

    // Whatever goes wrong with the log, the change itself goes through: an error in here is told to office.log_lost and to the log of PostgreSQL, and the
    // server finds out what is missing. Nobody waits long for a table of the log that somebody holds
    std::string body = std::format("            IF TG_OP = 'DELETE' THEN\n"
                                   "                {}\n"
                                   "            ELSIF TG_OP = 'TRUNCATE' THEN\n"
                                   "                {}\n",
                                   whole_rows(table, columns, "old_rows", true), whole_rows(table, columns, place, true));

    if (table.kept == Kept::Rows)
    {
        body += std::format("            ELSIF TG_OP = 'INSERT' THEN\n"
                            "                {}\n"
                            "            ELSE\n"
                            "                {}\n",
                            whole_rows(table, columns, "new_rows", false), changed_rows(table, columns, by_row));
    }

    std::vector<std::string> sql = {std::format("CREATE OR REPLACE FUNCTION {}() RETURNS trigger LANGUAGE plpgsql SET lock_timeout = '200ms' AS $office_log$\n"
                                                "BEGIN\n"
                                                "    BEGIN\n"
                                                "        IF (SELECT until > clock_timestamp() FROM office.log_word) THEN\n"
                                                "{}"
                                                "            END IF;\n"
                                                "        END IF;\n"
                                                "    EXCEPTION WHEN OTHERS THEN\n"
                                                "        PERFORM nextval('office.log_lost');\n"
                                                "        RAISE WARNING 'the log of changes lost one of %: %', TG_TABLE_NAME, SQLERRM;\n"
                                                "    END;\n\n"
                                                "    RETURN NULL;\n"
                                                "END $office_log$",
                                                function, body)};

    if (table.kept == Kept::Rows)
    {
        sql.push_back(std::format("CREATE OR REPLACE TRIGGER office_log_insert AFTER INSERT ON {} REFERENCING NEW TABLE AS new_rows FOR EACH STATEMENT EXECUTE FUNCTION {}()", place, function));
        sql.push_back(by_row ? std::format("CREATE OR REPLACE TRIGGER office_log_update AFTER UPDATE OF {} ON {} FOR EACH ROW EXECUTE FUNCTION {}()", looked_at, place, function)
                             : std::format("CREATE OR REPLACE TRIGGER office_log_update AFTER UPDATE ON {} REFERENCING OLD TABLE AS old_rows NEW TABLE AS new_rows "
                                           "FOR EACH STATEMENT EXECUTE FUNCTION {}()",
                                           place, function));
    }

    sql.push_back(std::format("CREATE OR REPLACE TRIGGER office_log_delete AFTER DELETE ON {} REFERENCING OLD TABLE AS old_rows FOR EACH STATEMENT EXECUTE FUNCTION {}()", place, function));

    // Before it, afterwards there is nothing left to read
    sql.push_back(std::format("CREATE OR REPLACE TRIGGER office_log_truncate BEFORE TRUNCATE ON {} FOR EACH STATEMENT EXECUTE FUNCTION {}()", place, function));

    return sql;
}
