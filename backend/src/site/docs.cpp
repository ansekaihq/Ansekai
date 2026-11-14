#include "anteiku/site/site.hpp"

#include "anteiku/auth/routes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <vector>
#include <string_view>

/**
 * Usings
 */
using anteiku::db::DatabaseError;
using anteiku::db::Row;
using anteiku::http::error_response;
using anteiku::http::Request;
using anteiku::http::Response;
using anteiku::http::RouteMode;
using anteiku::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::size_t kMaxTitle = 120;
constexpr std::size_t kMaxSection = 60;
constexpr std::size_t kMaxSlug = 80;
constexpr std::size_t kMaxBody = 120 * 1024; // A long page with tables and code still fits, the request around it has 128 KB
constexpr int kMaxDocs = 500;
constexpr int kStep = 10; // Positions leave room between documents, a new one goes between two without moving the rest

#define ANTEIKU_DOC_TIME(column) "to_char(" column " AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"
#define ANTEIKU_DOC_COLUMNS "id, slug, title, section, position, published, " ANTEIKU_DOC_TIME("updated_at")

namespace
{
    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    bool is_uuid(std::string_view text)
    {
        if (text.size() != 36)
        {
            return false;
        }

        for (std::size_t index = 0; index < text.size(); index++)
        {
            bool dash = index == 8 || index == 13 || index == 18 || index == 23;

            if (dash ? text[index] != '-' : !std::isxdigit(static_cast<unsigned char>(text[index])))
            {
                return false;
            }
        }

        return true;
    }

    // Small letters and digits with single dashes between them, the address of a page
    bool valid_slug(std::string_view slug)
    {
        if (slug.empty() || slug.size() > kMaxSlug || slug.front() == '-' || slug.back() == '-' || slug.find("--") != std::string_view::npos)
        {
            return false;
        }

        return std::ranges::all_of(slug, [](char letter) { return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '-'; });
    }

    json summary_json(const Row &row)
    {
        return {{"id", *row[0]}, {"slug", *row[1]}, {"title", *row[2]}, {"section", *row[3]}, {"position", std::stoi(*row[4])}, {"published", *row[5] == "t"}, {"updatedAt", *row[6]}};
    }

    // The published documents in their order, the docs site builds its menu from these
    Response public_list(const Request &)
    {
        json docs = json::array();

        for (const Row &row : anteiku::db::thread_connection().query("SELECT " ANTEIKU_DOC_COLUMNS " FROM docs WHERE published ORDER BY position, title"))
        {
            json doc = summary_json(row);

            doc.erase("id");
            doc.erase("published");
            docs.push_back(std::move(doc));
        }

        return {.body = json{{"docs", docs}}.dump()};
    }

    Response public_page(const Request &request)
    {
        auto rows = anteiku::db::thread_connection().query("SELECT " ANTEIKU_DOC_COLUMNS ", body FROM docs WHERE slug = $1 AND published", {request.query_value("slug")});

        if (rows.empty())
        {
            return error_response(404, "doc_not_found");
        }

        json doc = summary_json(rows.front());

        doc.erase("id");
        doc.erase("published");
        doc["body"] = *rows.front()[7];

        return {.body = json{{"doc", doc}}.dump()};
    }

    Response admin_list(const Request &request)
    {
        if (!anteiku::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        json docs = json::array();

        for (const Row &row : anteiku::db::thread_connection().query("SELECT " ANTEIKU_DOC_COLUMNS " FROM docs ORDER BY position, title"))
        {
            docs.push_back(summary_json(row));
        }

        return {.body = json{{"docs", docs}}.dump()};
    }

    Response admin_detail(const Request &request)
    {
        std::string id = request.query_value("id");

        if (!anteiku::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        auto rows = is_uuid(id) ? anteiku::db::thread_connection().query("SELECT " ANTEIKU_DOC_COLUMNS ", body FROM docs WHERE id = $1", {id}) : anteiku::db::Rows{};

        if (rows.empty())
        {
            return error_response(404, "doc_not_found");
        }

        json doc = summary_json(rows.front());

        doc["body"] = *rows.front()[7];

        return {.body = json{{"doc", doc}}.dump()};
    }

    // Every change of the admin side comes in a JSON body, a document it names must exist
    std::optional<Response> read_change(const Request &request, json &body, bool needs_doc)
    {
        body = json::parse(request.body, nullptr, false);

        if (!anteiku::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        if (!anteiku::auth::is_json(request) || !body.is_object())
        {
            return error_response(400, "invalid_request");
        }

        if (needs_doc && (!is_uuid(text_field(body, "id")) || anteiku::db::thread_connection().query("SELECT 1 FROM docs WHERE id = $1", {text_field(body, "id")}).empty()))
        {
            return error_response(404, "doc_not_found");
        }

        return std::nullopt;
    }

    std::optional<Response> check_fields(const std::string &slug, const std::string &title, const std::string &section)
    {
        if (!valid_slug(slug))
        {
            return error_response(400, "invalid_slug");
        }

        if (title.empty() || title.size() > kMaxTitle)
        {
            return error_response(400, "invalid_title");
        }

        if (section.size() > kMaxSection)
        {
            return error_response(400, "invalid_section");
        }

        return std::nullopt;
    }

    // A new document goes to the end of its section, or to the end of all when the section is new
    Response admin_create(const Request &request)
    {
        json body;

        if (auto stop = read_change(request, body, false))
        {
            return *stop;
        }

        std::string slug = text_field(body, "slug");
        std::string title = text_field(body, "title");
        std::string section = text_field(body, "section");

        if (auto stop = check_fields(slug, title, section))
        {
            return *stop;
        }

        auto &database = anteiku::db::thread_connection();

        if (std::stoi(*database.query("SELECT count(*) FROM docs").front()[0]) >= kMaxDocs)
        {
            return error_response(403, "too_many_docs");
        }

        try
        {
            auto rows = database.query("INSERT INTO docs (slug, title, section, position, body) VALUES ($1, $2, $3, "
                                       "COALESCE((SELECT max(position) FROM docs WHERE section = $3), (SELECT max(position) FROM docs), 0) + 1, $4) RETURNING id",
                                       {slug, title, section, "# " + title + "\n\n"});

            // The new one sits right after the last of its section, the ones after it make room
            database.query("WITH ordered AS (SELECT id, row_number() OVER (ORDER BY position, created_at) AS place FROM docs) "
                           "UPDATE docs SET position = ordered.place * $1 FROM ordered WHERE docs.id = ordered.id",
                           {std::to_string(kStep)});

            return {.status = 201, .body = json{{"id", *rows.front()[0]}}.dump()};
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "slug_taken");
        }
    }

    Response admin_save(const Request &request)
    {
        json body;

        if (auto stop = read_change(request, body, true))
        {
            return *stop;
        }

        std::string slug = text_field(body, "slug");
        std::string title = text_field(body, "title");
        std::string section = text_field(body, "section");
        std::string text = text_field(body, "body");
        auto published = body.find("published");

        if (auto stop = check_fields(slug, title, section))
        {
            return *stop;
        }

        if (text.size() > kMaxBody)
        {
            return error_response(413, "body_too_large");
        }

        if (published == body.end() || !published->is_boolean())
        {
            return error_response(400, "invalid_request");
        }

        try
        {
            anteiku::db::thread_connection().query("UPDATE docs SET slug = $2, title = $3, section = $4, body = $5, published = $6, updated_at = now() WHERE id = $1",
                                                   {text_field(body, "id"), slug, title, section, text, published->get<bool>() ? "true" : "false"});
        }
        catch (const DatabaseError &error)
        {
            if (!error.unique_violation())
            {
                throw;
            }

            return error_response(409, "slug_taken");
        }

        return {.body = "{}"};
    }

    // Up or down by one place, a document that crosses into another section takes its name
    Response admin_move(const Request &request)
    {
        json body;

        if (auto stop = read_change(request, body, true))
        {
            return *stop;
        }

        std::string direction = text_field(body, "direction");

        if (direction != "up" && direction != "down")
        {
            return error_response(400, "invalid_direction");
        }

        auto &database = anteiku::db::thread_connection();
        anteiku::db::Transaction transaction(database);
        auto rows = database.query("SELECT id FROM docs ORDER BY position, created_at");
        std::vector<std::string> order;

        for (const Row &row : rows)
        {
            order.push_back(*row[0]);
        }

        auto found = std::ranges::find(order, text_field(body, "id"));
        auto index = static_cast<std::size_t>(found - order.begin());

        if (direction == "up" && index > 0)
        {
            std::swap(order[index], order[index - 1]);
        }
        else if (direction == "down" && index + 1 < order.size())
        {
            std::swap(order[index], order[index + 1]);
        }

        for (std::size_t place = 0; place < order.size(); place++)
        {
            database.query("UPDATE docs SET position = $2 WHERE id = $1", {order[place], std::to_string(static_cast<int>(place + 1) * kStep)});
        }

        transaction.commit();

        return {.body = "{}"};
    }

    Response admin_delete(const Request &request)
    {
        json body;

        if (auto stop = read_change(request, body, true))
        {
            return *stop;
        }

        anteiku::db::thread_connection().query("DELETE FROM docs WHERE id = $1", {text_field(body, "id")});

        return {.body = "{}"};
    }
} // namespace

/**
 * Add the routes of the docs
 */
void anteiku::site::add_doc_routes(Router &router)
{
    router.add("GET", "/api/docs", [](const Request &request) { return public_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/docs/page", [](const Request &request) { return public_page(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/docs", [](const Request &request) { return admin_list(request); }, RouteMode::Blocking);
    router.add("GET", "/api/admin/doc", [](const Request &request) { return admin_detail(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/docs/create", [](const Request &request) { return admin_create(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/docs/save", [](const Request &request) { return admin_save(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/docs/move", [](const Request &request) { return admin_move(request); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/docs/delete", [](const Request &request) { return admin_delete(request); }, RouteMode::Blocking);
}
