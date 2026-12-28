#include "ansekai/game_mail/templates.hpp"

#include "ansekai/core/ids.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/game_mail/pixels.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <iostream>
#include <map>
#include <ranges>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::game_mail::Listed;
using ansekai::game_mail::Part;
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
constexpr std::size_t kMaxImagesOfMail = 300 * 1000; // Together: every mail carries them
constexpr double kHighestPicture = 1000;     // Points, as it is drawn
constexpr double kFarthestApart = 700;       // Points of pictures and spaces in a mail with a code: who never asked for it has to see the line that says so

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

    // The pictures of a mail as an array of PostgreSQL. A picture of another game would leave with the mails of this one, and all of them travel in every mail, so
    // they are made here once like for a player. One that is as narrow as a line would be drawn as high as a house and push everything below it out of sight
    std::string pictures_of(Database &database, const std::string &game_id, const Template &content, bool codes, std::string &wrong)
    {
        std::vector<std::string> wanted = ansekai::game_mail::images_of(content);
        std::map<std::string, std::string> images = ansekai::game_mail::images(database, game_id, wanted);
        std::string ids = "{";
        std::size_t bytes = 0;

        for (const std::string &image : wanted)
        {
            if (!images.contains(image))
            {
                wrong = "image_not_found";
                return "";
            }

            bytes += images[image].size();
            ids += (ids.size() > 1 ? "," : "") + image;
        }

        // What is drawn or cut has to be one this server can take apart. Any other one is only handed on
        for (const Part &part : content.rows | std::views::join)
        {
            if (!part.image.empty() && (part.type == Part::Type::Qr || part.height > 0) && !ansekai::game_mail::read_png(images[part.image]))
            {
                wrong = part.type == Part::Type::Qr ? "invalid_logo" : "invalid_shape";
                return "";
            }
        }

        if (bytes > kMaxImagesOfMail)
        {
            wrong = "images_too_large";
            return "";
        }

        std::map<std::string, std::string> made = ansekai::game_mail::drawn(content, ansekai::game_mail::samples(content), images);
        double apart = 0; // What stands between the words of a mail with a code

        bytes = 0;

        for (const auto &[name, png] : made)
        {
            bytes += png.size();
        }

        for (const auto &beside : content.rows)
        {
            int place = ansekai::game_mail::place_of(beside.size());
            double highest = 0;

            for (const Part &part : beside)
            {
                double width = place * part.width / 100.0;
                double height = part.type == Part::Type::Qr ? width : part.type == Part::Type::Image ? part.height : 0;

                // By the sides it really has: a line can't be cut to every shape
                if (part.type == Part::Type::Image && !part.image.empty())
                {
                    auto picture = ansekai::game_mail::clean_png(made[ansekai::game_mail::picture_name(part, place, 0)]);

                    height = picture ? width * picture->height / picture->width : kHighestPicture + 1;
                }

                wrong = wrong.empty() && height > kHighestPicture ? "image_too_tall" : wrong;
                highest = std::max(highest, height + part.above + part.below + (part.type == Part::Type::Space ? part.height : 0));
            }

            apart += highest;
        }

        wrong = !wrong.empty() ? wrong : bytes > kMaxImagesOfMail ? "images_too_large" : codes && apart > kFarthestApart ? "words_too_far" : "";

        return ids + "}";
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

    for (const auto &row : database.query("SELECT t.id, t.name, t.version, to_char(t.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), v.content::text "
                                          "FROM mail_templates t JOIN mail_template_versions v ON v.template_id = t.id AND v.version = t.version WHERE t.game_id = $1 ORDER BY t.name",
                                          {game_id}))
    {
        found.push_back({*row[0], *row[1], std::stoi(*row[2]), *row[3], content_of(*row[4]), 0});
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
        for (const std::string &language : content.languages)
        {
            write_template(content, language, samples(content), {}, {});
        }
    }
    catch (const TooLarge &)
    {
        return "mail_too_large";
    }

    db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    std::string wrong;
    std::string ids = pictures_of(database, game_id, content, false, wrong);

    if (!wrong.empty())
    {
        return wrong;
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
                   {id, game_id, *saved.front()[1], text, ids});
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
 * How the mails with codes of a kind look
 */
Template ansekai::game_mail::code_look(Database &database, const std::string &game_id, const std::string &kind)
{
    auto saved = database.query("SELECT content::text FROM mail_code_designs WHERE game_id = $1 AND kind = $2", {game_id, kind == "move" ? "change" : kind});
    std::string wrong;

    if (auto design = saved.empty() ? std::nullopt : read_code_design(core::parse_json(*saved.front()[0]), wrong))
    {
        return std::move(*design);
    }

    // Nobody designed it yet: the color and the logo a game picked in 1.21.0, which was 56 points high
    auto picked = database.query("SELECT l.accent, COALESCE(i.id::text, ''), COALESCE(56 * 100 * i.width / (496 * greatest(i.height, 1)), 30) FROM mail_looks l LEFT JOIN mail_images i ON i.id = l.logo "
                                 "WHERE l.game_id = $1",
                                 {game_id});

    return picked.empty() ? code_design() : code_design(*picked.front()[0], *picked.front()[1], std::stoi(*picked.front()[2]));
}

/**
 * Save how they look
 */
std::string ansekai::game_mail::save_code_look(Database &database, const std::string &game_id, const std::vector<std::string> &kinds, const Template &design)
{
    db::Transaction transaction(database);
    one_at_a_time(database, game_id);

    std::string wrong;
    std::string ids = pictures_of(database, game_id, design, true, wrong);

    if (!wrong.empty())
    {
        return wrong;
    }

    for (const std::string &kind : kinds)
    {
        database.query("INSERT INTO mail_code_designs (game_id, kind, content, images) VALUES ($1, $2, $3::jsonb, $4::uuid[]) "
                       "ON CONFLICT (game_id, kind) DO UPDATE SET content = EXCLUDED.content, images = EXCLUDED.images, updated_at = now()",
                       {game_id, kind, template_json(design).dump(), ids});
    }

    transaction.commit();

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
                   "AND NOT EXISTS (SELECT 1 FROM mail_code_designs d WHERE d.game_id = i.game_id AND i.id = ANY(d.images)) "
                   "AND NOT EXISTS (SELECT 1 FROM mail_template_versions v WHERE v.game_id = i.game_id AND i.id = ANY(v.images)) LIMIT 200))");
}
