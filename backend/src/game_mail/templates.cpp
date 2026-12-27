#include "ansekai/game_mail/templates.hpp"

#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <iostream>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Listed;
using ansekai::game_mail::Look;
using ansekai::game_mail::Stored;
using ansekai::game_mail::Template;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kMostTemplates = 50;
constexpr int kMostImages = 100;
constexpr int kKeptNames = 20;    // Of a template
constexpr int kKeptVersions = 5; // Of a template, beside the ones a mail waits with
constexpr std::size_t kMaxImageBytes = 200 * 1000;
constexpr int kMaxImagesOfMail = 300 * 1000; // Together: every mail carries them

namespace
{
    std::string hex_of(std::string_view data)
    {
        constexpr std::string_view kDigits = "0123456789abcdef";
        std::string hex;

        for (unsigned char byte : data)
        {
            hex += kDigits[byte >> 4];
            hex += kDigits[byte & 15];
        }

        return hex;
    }

    std::string bytes_of(std::string_view hex)
    {
        auto digit = [](char sign) { return sign <= '9' ? sign - '0' : sign - 'a' + 10; };
        std::string bytes;

        for (std::size_t at = 0; at + 1 < hex.size(); at += 2)
        {
            bytes += static_cast<char>(digit(hex[at]) << 4 | digit(hex[at + 1]));
        }

        return bytes;
    }

    bool valid_name(std::string_view name)
    {
        return !name.empty() && name.size() <= 40 && name.front() != '-' &&
               std::ranges::all_of(name, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '-'; });
    }

    // Checked again on its way out: what an older or a newer version of this server saved, or a hand in the database, is no way around the rules
    std::optional<Template> content_of(const std::string &text)
    {
        std::string wrong;

        return ansekai::game_mail::read_template(ansekai::core::parse_json(text), wrong);
    }

    // The names a template had lately, and of a game no more than it can have templates many times over
    void remember_name(Database &database, const std::string &game_id, const std::string &id, const std::string &name)
    {
        // Another one that is still there gave the name away: from now on the two are different things, and a no to one is none to the other
        database.query("DELETE FROM mail_template_names n USING mail_templates t WHERE n.game_id = $1 AND n.name = $2 AND n.template_id <> $3 AND t.id = n.template_id", {game_id, name, id});
        database.query("INSERT INTO mail_template_names (game_id, name, template_id) VALUES ($1, $2, $3) ON CONFLICT (game_id, name, template_id) DO UPDATE SET used_at = now()", {game_id, name, id});
        database.query("DELETE FROM mail_template_names WHERE ctid = ANY(ARRAY(SELECT ctid FROM mail_template_names WHERE template_id = $1 ORDER BY used_at DESC OFFSET $2::int))",
                       {id, std::to_string(kKeptNames)});
        database.query("DELETE FROM mail_template_names WHERE ctid = ANY(ARRAY(SELECT ctid FROM mail_template_names WHERE game_id = $1 ORDER BY used_at DESC OFFSET $2::int))",
                       {game_id, std::to_string(kKeptNames * kMostTemplates)});
    }

    void one_at_a_time(Database &database, const std::string &game_id)
    {
        ansekai::db::line_up(database, "game mail " + game_id);
    }
} // namespace

/**
 * The templates of a game
 */
std::vector<Listed> ansekai::game_mail::templates(Database &database, const std::string &game_id)
{
    std::vector<Listed> found;

    for (const auto &row : database.query("SELECT t.id, t.name, t.version, to_char(t.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), v.content->>'subject', v.content->>'accent', "
                                          "(SELECT COALESCE(string_agg(p->>'name', ',' ORDER BY place), '') FROM jsonb_array_elements(v.content->'parameters') WITH ORDINALITY AS list (p, place)) "
                                          "FROM mail_templates t JOIN mail_template_versions v ON v.template_id = t.id AND v.version = t.version WHERE t.game_id = $1 ORDER BY t.name",
                                          {game_id}))
    {
        found.push_back({*row[0], *row[1], std::stoi(*row[2]), *row[3], row[4].value_or(""), row[5].value_or(""), *row[6], 0});
    }

    // Read once for all of them, each of the three ways to say no by its own index
    for (const auto &row : database.query("SELECT no.id, count(*) FROM (SELECT t.id, r.player_id FROM mail_templates t JOIN mail_refusals r ON r.template_id = t.id WHERE t.game_id = $1 "
                                          "UNION SELECT t.id, r.player_id FROM mail_templates t JOIN mail_refusals r ON r.game_id = t.game_id AND r.kind = 'template' AND r.value = t.name WHERE t.game_id = $1 "
                                          "UNION SELECT t.id, r.player_id FROM mail_templates t JOIN mail_template_names n ON n.game_id = t.game_id AND n.name = t.name "
                                          "JOIN mail_refusals r ON r.template_id = n.template_id WHERE t.game_id = $1) no GROUP BY no.id",
                                          {game_id}))
    {
        auto listed = std::ranges::find(found, *row[0], &Listed::id);

        if (listed != found.end())
        {
            listed->opted_out = std::stoll(*row[1]);
        }
    }

    return found;
}

/**
 * One template by its id
 */
std::optional<Stored> ansekai::game_mail::template_by_id(Database &database, const std::string &game_id, const std::string &id)
{
    auto rows = database.query("SELECT t.id, t.name, t.version, v.content::text FROM mail_templates t JOIN mail_template_versions v ON v.template_id = t.id AND v.version = t.version "
                               "WHERE t.game_id = $1 AND t.id = $2",
                               {game_id, id});
    auto content = rows.empty() ? std::nullopt : content_of(*rows.front()[3]);

    return content ? std::optional(Stored{*rows.front()[0], *rows.front()[1], std::stoi(*rows.front()[2]), std::move(*content)}) : std::nullopt;
}

/**
 * The template with a name
 */
std::optional<Stored> ansekai::game_mail::template_by_name(Database &database, const std::string &game_id, const std::string &name)
{
    if (!valid_name(name))
    {
        return std::nullopt;
    }

    auto rows = database.query("SELECT t.id, t.name, t.version, v.content::text FROM mail_templates t JOIN mail_template_versions v ON v.template_id = t.id AND v.version = t.version "
                               "WHERE t.game_id = $1 AND t.name = $2",
                               {game_id, name});
    auto content = rows.empty() ? std::nullopt : content_of(*rows.front()[3]);

    return content ? std::optional(Stored{*rows.front()[0], *rows.front()[1], std::stoi(*rows.front()[2]), std::move(*content)}) : std::nullopt;
}

/**
 * One version of a template
 */
std::optional<Template> ansekai::game_mail::template_version(Database &database, const std::string &template_id, int version)
{
    auto rows = database.query("SELECT content::text FROM mail_template_versions WHERE template_id = $1 AND version = $2::int", {template_id, std::to_string(version)});

    return rows.empty() ? std::nullopt : content_of(*rows.front()[0]);
}

/**
 * Save a template
 */
std::string ansekai::game_mail::save_template(Database &database, const std::string &game_id, std::string &id, const std::string &name, const Template &content)
{
    if (!valid_name(name))
    {
        return "invalid_name";
    }

    // One that can't be sent with its own samples can't be sent at all
    try
    {
        write_template(content, samples(content), {}, {});
    }
    catch (const TooLarge &)
    {
        return "mail_too_large";
    }

    db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    // A picture of another game would leave with the mails of this one
    auto wanted = images_of(content);

    for (const std::string &image : wanted)
    {
        if (database.query("SELECT 1 FROM mail_images WHERE id = $1 AND game_id = $2", {image, game_id}).empty())
        {
            return "image_not_found";
        }
    }

    std::string ids = "{";

    for (const std::string &image : wanted)
    {
        ids += (ids.size() > 1 ? "," : "") + image;
    }

    if (std::stoi(*database.query("SELECT COALESCE(sum(octet_length(data)), 0) FROM mail_images WHERE id = ANY($1::uuid[])", {ids + "}"}).front()[0]) > kMaxImagesOfMail)
    {
        return "images_too_large";
    }

    if (!database.query("SELECT 1 FROM mail_templates WHERE game_id = $1 AND name = $2 AND id::text <> $3", {game_id, name, id}).empty())
    {
        return "name_taken";
    }

    std::string text = template_json(content).dump();
    db::Rows saved;

    if (id.empty())
    {
        if (std::stoi(*database.query("SELECT count(*) FROM mail_templates WHERE game_id = $1", {game_id}).front()[0]) >= kMostTemplates)
        {
            return "too_many_templates";
        }

        saved = database.query("INSERT INTO mail_templates (game_id, name) VALUES ($1, $2) RETURNING id, version", {game_id, name});
    }
    else
    {
        // The same content is no new version
        auto same = database.query("SELECT 1 FROM mail_templates t JOIN mail_template_versions v ON v.template_id = t.id AND v.version = t.version WHERE t.id = $1 AND t.game_id = $2 "
                                   "AND v.content = $3::jsonb",
                                   {id, game_id, text});

        if (!same.empty())
        {
            database.query("UPDATE mail_templates SET name = $3, updated_at = now() WHERE id = $1 AND game_id = $2", {id, game_id, name});
            remember_name(database, game_id, id, name);
            transaction.commit();

            return "";
        }

        saved = database.query("UPDATE mail_templates SET name = $3, version = version + 1, updated_at = now() WHERE id = $1 AND game_id = $2 RETURNING id, version", {id, game_id, name});
    }

    if (saved.empty())
    {
        return "template_not_found";
    }

    id = *saved.front()[0];
    remember_name(database, game_id, id, name);
    database.query("INSERT INTO mail_template_versions (template_id, game_id, version, content, images) VALUES ($1, $2, $3::int, $4::jsonb, $5::uuid[])",
                   {id, game_id, *saved.front()[1], text, ids + "}"});
    database.query("DELETE FROM mail_template_versions v WHERE v.template_id = $1 AND v.version <= $2::int - $3::int "
                   "AND NOT EXISTS (SELECT 1 FROM game_mails m WHERE m.template_id = v.template_id AND m.template_version = v.version AND m.state = 'waiting')",
                   {id, *saved.front()[1], std::to_string(kKeptVersions)});
    transaction.commit();

    return "";
}

/**
 * Delete a template
 */
bool ansekai::game_mail::delete_template(Database &database, const std::string &game_id, const std::string &id)
{
    // Mails that wait for it find nothing to say then and aren't sent
    return !database.query("DELETE FROM mail_templates WHERE id = $1 AND game_id = $2 RETURNING 1", {id, game_id}).empty();
}

/**
 * Keep a picture
 */
std::string ansekai::game_mail::add_image(Database &database, const std::string &game_id, std::string_view data, std::string &wrong)
{
    auto picture = data.size() <= kMaxImageBytes ? clean_png(data) : std::nullopt;

    if (!picture)
    {
        wrong = data.size() > kMaxImageBytes ? "image_too_large" : "invalid_image";
        return "";
    }

    db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    if (std::stoi(*database.query("SELECT count(*) FROM mail_images WHERE game_id = $1", {game_id}).front()[0]) >= kMostImages)
    {
        wrong = "too_many_images";
        return "";
    }

    auto rows = database.query("INSERT INTO mail_images (game_id, data, width, height) VALUES ($1, decode($2, 'hex'), $3::int, $4::int) RETURNING id",
                               {game_id, hex_of(picture->data), std::to_string(picture->width), std::to_string(picture->height)});

    transaction.commit();

    return *rows.front()[0];
}

/**
 * The bytes of pictures
 */
std::map<std::string, std::string> ansekai::game_mail::images(Database &database, const std::string &game_id, const std::vector<std::string> &ids)
{
    std::map<std::string, std::string> found;

    for (const std::string &id : ids)
    {
        auto rows = core::is_uuid(id) ? database.query("SELECT encode(data, 'hex') FROM mail_images WHERE id = $1 AND game_id = $2", {id, game_id}) : db::Rows{};

        if (!rows.empty())
        {
            found.emplace(id, bytes_of(*rows.front()[0]));
        }
    }

    return found;
}

/**
 * How the mails with codes look
 */
Look ansekai::game_mail::look(Database &database, const std::string &game_id)
{
    auto rows = database.query("SELECT accent, COALESCE(logo::text, '') FROM mail_looks WHERE game_id = $1", {game_id});

    return rows.empty() ? Look{} : Look{*rows.front()[0], *rows.front()[1]};
}

/**
 * Save how they look
 */
std::string ansekai::game_mail::save_look(Database &database, const std::string &game_id, const Look &look)
{
    bool color = look.accent.size() == 7 && look.accent[0] == '#' &&
                 std::ranges::all_of(look.accent.substr(1), [](char sign) { return (sign >= '0' && sign <= '9') || (sign >= 'a' && sign <= 'f'); });

    if (!color)
    {
        return "invalid_color";
    }

    if (!look.logo.empty() && (!core::is_uuid(look.logo) || database.query("SELECT 1 FROM mail_images WHERE id = $1 AND game_id = $2", {look.logo, game_id}).empty()))
    {
        return "image_not_found";
    }

    database.query("INSERT INTO mail_looks (game_id, accent, logo) VALUES ($1, $2, NULLIF($3, '')::uuid) ON CONFLICT (game_id) DO UPDATE SET accent = $2, logo = NULLIF($3, '')::uuid",
                   {game_id, look.accent, look.logo});

    return "";
}

/**
 * Forget what nobody needs
 */
void ansekai::game_mail::clean_templates(Database &database)
{
    // Only the newest version is ever read again, beside the ones a mail waits with
    database.query("DELETE FROM mail_template_versions WHERE ctid = ANY(ARRAY(SELECT v.ctid FROM mail_template_versions v JOIN mail_templates t ON t.id = v.template_id "
                   "WHERE v.version < t.version AND v.created_at < now() - interval '1 hour' AND NOT EXISTS (SELECT 1 FROM game_mails m WHERE m.template_id = v.template_id AND m.template_version = v.version AND m.state = 'waiting') LIMIT 200))");

    // A day for a picture that was put up and whose template isn't saved yet
    database.query("DELETE FROM mail_images WHERE ctid = ANY(ARRAY(SELECT i.ctid FROM mail_images i WHERE i.created_at < now() - interval '1 day' "
                   "AND NOT EXISTS (SELECT 1 FROM mail_looks l WHERE l.game_id = i.game_id AND l.logo = i.id) "
                   "AND NOT EXISTS (SELECT 1 FROM mail_template_versions v WHERE v.game_id = i.game_id AND i.id = ANY(v.images)) LIMIT 200))");
}
