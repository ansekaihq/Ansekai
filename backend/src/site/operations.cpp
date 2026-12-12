#include "ansekai/site/operations.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/routes.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::http::Router;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kTimeoutSeconds = 20;
constexpr auto kTick = std::chrono::seconds(30);
constexpr int kCostsByHandSeconds = 3600; // A look by hand asks AWS again only after this, every ask costs a cent
constexpr const char *kCostsHost = "ce.us-east-1.amazonaws.com";
constexpr const char *kCostsTarget = "AWSInsightsIndexService.GetCostAndUsage";

namespace
{
    struct Settings
    {
        std::string key_id;
        std::string secret;
        std::string fake;
        std::chrono::seconds every{6 * 3600};
        int costs_seconds = 24 * 3600;
        int grace_seconds = 24 * 3600;
    } options;

    std::mutex checking; // The loop and a look by hand never ask at once

    struct Fetched
    {
        long status = 0; // 0 when the other side couldn't be reached
        std::string body;
    };

    std::size_t collect(char *data, std::size_t size, std::size_t count, void *output)
    {
        static_cast<std::string *>(output)->append(data, size * count);
        return size * count;
    }

    // The tests answer every outside call on one server of theirs: the scheme and the host go, the path stays
    std::string reach(const std::string &url)
    {
        if (options.fake.empty())
        {
            return url;
        }

        std::size_t host = url.find("://");
        std::size_t path = host == std::string::npos ? std::string::npos : url.find('/', host + 3);

        return options.fake + (path == std::string::npos ? "/" : url.substr(path));
    }

    Fetched fetch(const std::string &url, const std::vector<std::string> &header_lines = {}, const std::string *body = nullptr)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        std::string target = reach(url);
        curl_slist *headers = curl_slist_append(nullptr, "User-Agent: Ansekai");

        for (const auto &line : header_lines)
        {
            headers = curl_slist_append(headers, line.c_str());
        }

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> header_list(headers, curl_slist_free_all);
        Fetched fetched;

        curl_easy_setopt(curl.get(), CURLOPT_URL, target.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, header_list.get());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &fetched.body);

        if (body)
        {
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body->c_str());
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
        }

        if (curl_easy_perform(curl.get()) == CURLE_OK)
        {
            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &fetched.status);
        }

        return fetched;
    }

    std::string text_field(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::string trimmed(std::string text)
    {
        text.erase(0, text.find_first_not_of(" \t\r\n"));
        text.erase(text.find_last_not_of(" \t\r\n") + 1);
        return text;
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

    bool plain(std::string_view text, std::string_view extra)
    {
        return !text.empty() && std::all_of(text.begin(), text.end(), [&](char letter)
                                            { return std::isalnum(static_cast<unsigned char>(letter)) || extra.find(letter) != std::string_view::npos; });
    }

    // What comes after a marker in an address, up to the next slash, question mark or hash
    std::string part_after(const std::string &url, std::string_view marker, int parts = 1)
    {
        std::size_t start = url.find(marker);

        if (start == std::string::npos)
        {
            return "";
        }

        start += marker.size();
        std::size_t end = start;

        for (int part = 0; part < parts; part++)
        {
            end = url.find_first_of("/?#", part == 0 ? start : end + 1);

            if (end == std::string::npos)
            {
                end = url.size();
                return part == parts - 1 ? url.substr(start, end - start) : "";
            }
        }

        return url.substr(start, end - start);
    }

    // owner/repo of a repository on GitHub, from that or its address
    std::string github_repo(std::string text)
    {
        text = trimmed(text);

        if (text.find("github.com/") != std::string::npos)
        {
            text = part_after(text, "github.com/", 2);
        }

        if (text.ends_with(".git"))
        {
            text.resize(text.size() - 4);
        }

        std::size_t slash = text.find('/');

        if (slash == std::string::npos || text.find('/', slash + 1) != std::string::npos || !plain(text.substr(0, slash), "-_.") ||
            !plain(text.substr(slash + 1), "-_."))
        {
            return "";
        }

        return text;
    }

    // Where the API of a store tells the version of the listing at this address, empty for an address it doesn't know
    std::string version_api(const std::string &kind, const std::string &url)
    {
        if (kind == "npm")
        {
            std::string name = part_after(url, "npmjs.com/package/", url.find("/package/@") != std::string::npos ? 2 : 1);

            if (name.empty() || !plain(name, "@/-_."))
            {
                return "";
            }

            std::string escaped = name;

            if (std::size_t slash = escaped.find('/'); slash != std::string::npos)
            {
                escaped.replace(slash, 1, "%2F");
            }

            return "https://registry.npmjs.org/" + escaped;
        }

        if (kind == "godot_assetlib")
        {
            std::string id = part_after(url, "godotengine.org/asset-library/asset/");

            return plain(id, "") && std::all_of(id.begin(), id.end(), ::isdigit) ? "https://godotengine.org/asset-library/api/asset/" + id : "";
        }

        if (kind == "godot_store")
        {
            std::string path = part_after(url, "store.godotengine.org/asset/", 2);
            std::size_t slash = path.find('/');

            return slash != std::string::npos && plain(path.substr(0, slash), "-_") && plain(path.substr(slash + 1), "-_")
                       ? "https://store.godotengine.org/api/v1/releases/" + path + "/"
                       : "";
        }

        // Unity has no API for it, an address of its store is enough
        return url.find("assetstore.unity.com/packages/") != std::string::npos ? "unity" : "";
    }

    std::string clean_version(std::string version)
    {
        version = trimmed(version);

        if (!version.empty() && (version[0] == 'v' || version[0] == 'V'))
        {
            version.erase(0, 1);
        }

        return version;
    }

    // Compare 1.2.10 with 1.3, the numbers count and not the letters; a part that isn't a number ends it
    int compare_versions(const std::string &first, const std::string &second)
    {
        auto numbers = [](const std::string &version)
        {
            std::vector<long> parts;
            std::size_t at = 0;

            while (at < version.size() && std::isdigit(static_cast<unsigned char>(version[at])))
            {
                std::size_t end = at;

                while (end < version.size() && std::isdigit(static_cast<unsigned char>(version[end])))
                {
                    end++;
                }

                parts.push_back(std::stol(version.substr(at, std::min<std::size_t>(end - at, 15))));

                if (end >= version.size() || version[end] != '.')
                {
                    break;
                }

                at = end + 1;
            }

            return parts;
        };

        auto left = numbers(first);
        auto right = numbers(second);

        for (std::size_t index = 0; index < std::max(left.size(), right.size()); index++)
        {
            long a = index < left.size() ? left[index] : 0;
            long b = index < right.size() ? right[index] : 0;

            if (a != b)
            {
                return a < b ? -1 : 1;
            }
        }

        return 0;
    }

    struct Look
    {
        std::string version;
        std::string problem;
    };

    Look latest_release(const std::string &repo)
    {
        Fetched fetched = fetch("https://api.github.com/repos/" + repo + "/releases/latest", {"Accept: application/vnd.github+json"});
        json body = json::parse(fetched.body, nullptr, false);

        if (fetched.status == 200 && body.is_object() && body.contains("tag_name") && body["tag_name"].is_string())
        {
            return {clean_version(body["tag_name"].get<std::string>()), ""};
        }

        return {"", fetched.status == 0 ? "GitHub couldn't be reached" : "GitHub answered " + std::to_string(fetched.status) + " for the latest release of " + repo};
    }

    Look store_version(const std::string &kind, const std::string &api)
    {
        Fetched fetched = fetch(api);
        json body = json::parse(fetched.body, nullptr, false);

        if (fetched.status != 200)
        {
            return {"", fetched.status == 0 ? "The store couldn't be reached" : "The store answered " + std::to_string(fetched.status)};
        }

        if (kind == "npm" && body.is_object() && body.contains("dist-tags") && body["dist-tags"].is_object())
        {
            return {clean_version(text_field(body["dist-tags"], "latest")), ""};
        }

        if (kind == "godot_assetlib" && body.is_object())
        {
            return {clean_version(text_field(body, "version_string")), ""};
        }

        // Every release the store has, the highest one is what people get
        if (kind == "godot_store" && body.is_array())
        {
            std::string highest;

            for (const auto &release : body)
            {
                std::string version = release.is_object() ? clean_version(text_field(release, "version")) : "";

                if (!version.empty() && (highest.empty() || compare_versions(highest, version) < 0))
                {
                    highest = version;
                }
            }

            return {highest, highest.empty() ? "The store has no release yet" : ""};
        }

        return {"", "The store answered something unknown"};
    }

    std::string store_name(const std::string &kind)
    {
        return kind == "npm" ? "npm" : kind == "godot_assetlib" ? "the Godot Asset Library" : kind == "godot_store" ? "the Godot Asset Store" : "the Unity Asset Store";
    }

    // Look at every store, GitHub once for each repository; a store behind longer than the grace is an alert until it catches up
    void check_stores(Database &database)
    {
        std::lock_guard lock(checking);
        std::map<std::string, Look> releases;

        for (const Row &row : database.query("SELECT id, kind, url, github, version FROM store_listings"))
        {
            std::string id = *row[0], kind = *row[1], url = *row[2], repo = *row[3];
            Look store{*row[4], ""};

            if (!releases.contains(repo))
            {
                releases[repo] = latest_release(repo);
            }

            if (kind != "unity")
            {
                store = store_version(kind, version_api(kind, url));
            }

            const Look &release = releases[repo];
            bool behind = !store.version.empty() && !release.version.empty() && compare_versions(store.version, release.version) < 0;
            std::string problem = !release.problem.empty() ? release.problem : store.problem;

            database.query("UPDATE store_listings SET version = CASE WHEN $2 = '' THEN version ELSE $2 END, latest = CASE WHEN $3 = '' THEN latest ELSE $3 END, "
                           "problem = $4, checked_at = now(), behind_since = CASE WHEN $5 THEN COALESCE(behind_since, now()) ELSE NULL END WHERE id = $1",
                           {id, store.version, release.version, problem, behind ? "true" : "false"});
        }

        for (const Row &row : database.query("SELECT id, name, kind, version, latest, behind_since IS NOT NULL AND behind_since <= now() - $1::interval "
                                             "FROM store_listings",
                                             {std::to_string(options.grace_seconds) + " seconds"}))
        {
            std::string key = "store " + *row[0];

            if (*row[5] == "t")
            {
                ansekai::site::alerts::raise(key, *row[1] + " is behind on " + store_name(*row[2]),
                                             "It shows " + *row[3] + ", the latest release on GitHub is " + *row[4]);
            }
            else
            {
                ansekai::site::alerts::clear(key);
            }
        }
    }

    std::string bytes_of(const std::string &hex)
    {
        std::string bytes;

        for (std::size_t at = 0; at + 1 < hex.size(); at += 2)
        {
            bytes.push_back(static_cast<char>(std::stoi(hex.substr(at, 2), nullptr, 16)));
        }

        return bytes;
    }

    std::string hmac(const std::string &key, const std::string &text)
    {
        return bytes_of(ansekai::auth::hmac_sha256_hex(key, text));
    }

    // One call of Cost Explorer signed with Signature Version 4 of AWS
    Fetched ask_costs(const json &request)
    {
        auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        std::string stamp = std::format("{:%Y%m%dT%H%M%SZ}", now);
        std::string day = stamp.substr(0, 8);
        std::string body = request.dump();
        std::string scope = day + "/us-east-1/ce/aws4_request";
        std::string signed_headers = "content-type;host;x-amz-date;x-amz-target";
        std::string canonical = "POST\n/\n\ncontent-type:application/x-amz-json-1.1\nhost:" + std::string(kCostsHost) + "\nx-amz-date:" + stamp +
                                "\nx-amz-target:" + kCostsTarget + "\n\n" + signed_headers + "\n" + ansekai::auth::sha256_hex(body);
        std::string to_sign = "AWS4-HMAC-SHA256\n" + stamp + "\n" + scope + "\n" + ansekai::auth::sha256_hex(canonical);
        std::string key = hmac(hmac(hmac(hmac("AWS4" + options.secret, day), "us-east-1"), "ce"), "aws4_request");
        std::string signature = ansekai::auth::hmac_sha256_hex(key, to_sign);

        return fetch(std::string("https://") + kCostsHost + "/",
                     {"Content-Type: application/x-amz-json-1.1", "X-Amz-Date: " + stamp, std::string("X-Amz-Target: ") + kCostsTarget,
                      "Authorization: AWS4-HMAC-SHA256 Credential=" + options.key_id + "/" + scope + ", SignedHeaders=" + signed_headers + ", Signature=" + signature},
                     &body);
    }

    // What EC2 cost each day of this month and the last one, by region; the days of the answer replace the ones kept
    void check_costs(Database &database)
    {
        std::lock_guard lock(checking);
        auto today = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
        std::chrono::year_month_day date{today};
        std::chrono::year_month previous = date.year() / date.month() - std::chrono::months(1);
        std::chrono::year_month_day start{previous.year(), previous.month(), std::chrono::day(1)};
        json request = {{"TimePeriod", {{"Start", std::format("{:%F}", std::chrono::sys_days(start))}, {"End", std::format("{:%F}", today)}}},
                        {"Granularity", "DAILY"},
                        {"Metrics", {"UnblendedCost"}},
                        {"Filter", {{"Dimensions", {{"Key", "SERVICE"}, {"Values", {"Amazon Elastic Compute Cloud - Compute", "EC2 - Other"}}}}}},
                        {"GroupBy", {{{"Type", "DIMENSION"}, {"Key", "REGION"}}}}};
        std::vector<std::vector<std::string>> rows;
        std::string problem;

        while (true)
        {
            Fetched fetched = ask_costs(request);
            json body = json::parse(fetched.body, nullptr, false);

            if (fetched.status != 200 || !body.is_object())
            {
                std::string words = body.is_object() ? (body.contains("message") ? text_field(body, "message") : text_field(body, "Message")) : "";

                problem = fetched.status == 0 ? "AWS couldn't be reached" : "AWS answered " + std::to_string(fetched.status) + (words.empty() ? "" : ": " + words);
                break;
            }

            for (const auto &period : body.value("ResultsByTime", json::array()))
            {
                std::string day = period.contains("TimePeriod") ? text_field(period["TimePeriod"], "Start") : "";

                for (const auto &group : period.value("Groups", json::array()))
                {
                    if (day.empty() || !group.contains("Keys") || group["Keys"].empty() || !group["Keys"][0].is_string() || !group.contains("Metrics") ||
                        !group["Metrics"].is_object())
                    {
                        continue;
                    }

                    const json cost = group["Metrics"].value("UnblendedCost", json::object());

                    rows.push_back({day, group["Keys"][0].get<std::string>(), text_field(cost, "Amount"), text_field(cost, "Unit")});
                }
            }

            if (text_field(body, "NextPageToken").empty())
            {
                break;
            }

            request["NextPageToken"] = body["NextPageToken"];
        }

        Transaction transaction(database);

        if (problem.empty())
        {
            database.query("DELETE FROM aws_costs WHERE day >= $1::date", {request["TimePeriod"]["Start"].get<std::string>()});

            for (const auto &row : rows)
            {
                database.query("INSERT INTO aws_costs (day, region, amount, currency) VALUES ($1::date, $2, $3::numeric, $4) "
                               "ON CONFLICT (day, region) DO UPDATE SET amount = EXCLUDED.amount, currency = EXCLUDED.currency",
                               {row[0], row[1], row[2].empty() ? "0" : row[2], row[3].empty() ? "USD" : row[3]});
            }
        }
        else
        {
            std::cerr << "the costs of EC2: " << problem << std::endl;
        }

        database.query("UPDATE site_settings SET aws_costs_checked_at = now(), aws_costs_problem = $1", {problem});
        transaction.commit();
    }

    bool costs_due(Database &database, int seconds)
    {
        if (options.key_id.empty() || options.secret.empty())
        {
            return false;
        }

        auto rows = database.query("SELECT aws_costs_checked_at IS NULL OR aws_costs_checked_at <= now() - $1::interval FROM site_settings",
                                   {std::to_string(seconds) + " seconds"});

        return !rows.empty() && *rows.front()[0] == "t";
    }

    double number(const Value &value)
    {
        return value && !value->empty() ? std::stod(*value) : 0;
    }

    std::string text_of(const Value &value)
    {
        return value ? *value : "";
    }

    json overview(Database &database)
    {
        json listings = json::array();
        json servers = json::array();
        int behind = 0;

        for (const Row &row : database.query("SELECT id, name, kind, url, github, version, latest, problem, to_char(checked_at, 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                                             "to_char(behind_since, 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM store_listings ORDER BY name, kind"))
        {
            behind += row[9] ? 1 : 0;
            listings.push_back({{"id", *row[0]},
                                {"name", *row[1]},
                                {"kind", *row[2]},
                                {"url", *row[3]},
                                {"github", *row[4]},
                                {"version", *row[5]},
                                {"latest", *row[6]},
                                {"problem", *row[7]},
                                {"checkedAt", text_of(row[8])},
                                {"behindSince", text_of(row[9])}});
        }

        // This month of each region, a server on EC2 shows the one of its region
        std::map<std::string, double> regions;
        json days = json::array();
        double month = 0, last_month = 0;
        std::string currency = "USD";

        for (const Row &row : database.query("SELECT region, SUM(amount), MIN(currency) FROM aws_costs WHERE day >= date_trunc('month', now() AT TIME ZONE 'UTC') GROUP BY region"))
        {
            regions[*row[0]] = number(row[1]);
            month += number(row[1]);
            currency = *row[2];
        }

        for (const Row &row : database.query("SELECT to_char(day, 'YYYY-MM-DD'), SUM(amount) FROM aws_costs WHERE day >= date_trunc('month', now() AT TIME ZONE 'UTC') "
                                             "GROUP BY day ORDER BY day"))
        {
            days.push_back({{"day", *row[0]}, {"amount", number(row[1])}});
        }

        for (const Row &row : database.query("SELECT SUM(amount) FROM aws_costs WHERE day >= date_trunc('month', now() AT TIME ZONE 'UTC') - interval '1 month' "
                                             "AND day < date_trunc('month', now() AT TIME ZONE 'UTC')"))
        {
            last_month = number(row[0]);
        }

        for (const Row &row : database.query("SELECT id, name, provider, region, address, monthly_cost, currency, to_char(renews_on, 'YYYY-MM-DD'), panel_url, notes, "
                                             "aws_region FROM servers ORDER BY provider, name"))
        {
            json server = {{"id", *row[0]},       {"name", *row[1]},          {"provider", *row[2]}, {"region", *row[3]},
                           {"address", *row[4]},  {"monthlyCost", number(row[5])}, {"currency", *row[6]}, {"renewsOn", text_of(row[7])},
                           {"panelUrl", *row[8]}, {"notes", *row[9]},         {"awsRegion", *row[10]}};

            if (!row[10]->empty())
            {
                server["awsMonth"] = regions.contains(*row[10]) ? regions[*row[10]] : 0.0;
            }

            servers.push_back(server);
        }

        json by_region = json::array();

        for (const auto &[region, amount] : regions)
        {
            by_region.push_back({{"region", region}, {"month", amount}});
        }

        auto checked = database.query("SELECT to_char(aws_costs_checked_at, 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), aws_costs_problem FROM site_settings");

        return {{"listings", listings},
                {"behind", behind},
                {"servers", servers},
                {"costs",
                 {{"configured", !options.key_id.empty() && !options.secret.empty()},
                  {"checkedAt", checked.empty() ? "" : text_of(checked.front()[0])},
                  {"problem", checked.empty() ? "" : text_of(checked.front()[1])},
                  {"currency", currency},
                  {"month", month},
                  {"lastMonth", last_month},
                  {"days", days},
                  {"regions", by_region}}}};
    }

    Response show(const Request &request)
    {
        if (!ansekai::site::admin_of(request))
        {
            return error_response(404, "not_found");
        }

        return {.body = overview(ansekai::db::thread_connection()).dump()};
    }

    std::optional<json> admin_body(const Request &request, Response &refused)
    {
        if (!ansekai::site::admin_of(request))
        {
            refused = error_response(404, "not_found");
            return std::nullopt;
        }

        json body = json::parse(request.body, nullptr, false);

        if (!ansekai::auth::is_json(request) || !body.is_object())
        {
            refused = error_response(400, "invalid_body");
            return std::nullopt;
        }

        return body;
    }

    // A new listing or a change of one, the next look tells what the store shows
    Response save_listing(const Request &request)
    {
        Response refused;
        auto body = admin_body(request, refused);

        if (!body)
        {
            return refused;
        }

        std::string id = text_field(*body, "id"), name = trimmed(text_field(*body, "name")), kind = text_field(*body, "kind"), url = trimmed(text_field(*body, "url"));
        std::string repo = github_repo(text_field(*body, "github")), version = clean_version(text_field(*body, "version"));

        if (name.empty() || name.size() > 100)
        {
            return error_response(400, "invalid_name");
        }

        if ((kind != "npm" && kind != "godot_assetlib" && kind != "godot_store" && kind != "unity") || !url.starts_with("https://") || url.size() > 500 ||
            version_api(kind, url).empty())
        {
            return error_response(400, "invalid_url");
        }

        if (repo.empty())
        {
            return error_response(400, "invalid_github");
        }

        if (version.size() > 40 || (!version.empty() && !plain(version, ".-+_")))
        {
            return error_response(400, "invalid_version");
        }

        auto &database = ansekai::db::thread_connection();

        if (!id.empty())
        {
            if (!is_uuid(id) || database.query("UPDATE store_listings SET name = $2, kind = $3, url = $4, github = $5, version = CASE WHEN $3 = 'unity' THEN $6 ELSE version END "
                                               "WHERE id = $1 RETURNING id",
                                               {id, name, kind, url, repo, version})
                                    .empty())
            {
                return error_response(404, "not_found");
            }
        }
        else
        {
            database.query("INSERT INTO store_listings (name, kind, url, github, version) VALUES ($1, $2, $3, $4, CASE WHEN $2 = 'unity' THEN $5 ELSE '' END)",
                           {name, kind, url, repo, version});
        }

        return {.body = overview(database).dump()};
    }

    Response save_server(const Request &request)
    {
        Response refused;
        auto body = admin_body(request, refused);

        if (!body)
        {
            return refused;
        }

        std::string id = text_field(*body, "id"), name = trimmed(text_field(*body, "name")), provider = trimmed(text_field(*body, "provider"));
        std::string region = trimmed(text_field(*body, "region")), address = trimmed(text_field(*body, "address")), currency = trimmed(text_field(*body, "currency"));
        std::string renews_on = trimmed(text_field(*body, "renewsOn")), panel_url = trimmed(text_field(*body, "panelUrl")), notes = trimmed(text_field(*body, "notes"));
        std::string aws_region = trimmed(text_field(*body, "awsRegion"));
        auto cost = body->find("monthlyCost");
        double monthly_cost = cost != body->end() && cost->is_number() ? cost->get<double>() : -1;

        if (name.empty() || name.size() > 100 || provider.empty() || provider.size() > 60 || region.size() > 60 || address.size() > 200 || notes.size() > 2000)
        {
            return error_response(400, "invalid_server");
        }

        if (monthly_cost < 0 || monthly_cost > 1e9)
        {
            return error_response(400, "invalid_cost");
        }

        if (currency.size() != 3 || !std::all_of(currency.begin(), currency.end(), [](char letter) { return letter >= 'A' && letter <= 'Z'; }))
        {
            return error_response(400, "invalid_currency");
        }

        bool date = renews_on.size() == 10 && renews_on[4] == '-' && renews_on[7] == '-' &&
                    std::all_of(renews_on.begin(), renews_on.end(), [](char letter) { return std::isdigit(static_cast<unsigned char>(letter)) || letter == '-'; });

        if (!renews_on.empty() && !date)
        {
            return error_response(400, "invalid_date");
        }

        if ((!panel_url.empty() && !panel_url.starts_with("https://")) || panel_url.size() > 500)
        {
            return error_response(400, "invalid_panel_url");
        }

        if (!aws_region.empty() && (aws_region.size() > 30 || !plain(aws_region, "-")))
        {
            return error_response(400, "invalid_aws_region");
        }

        auto &database = ansekai::db::thread_connection();
        std::vector<Value> values = {name, provider, region, address, std::format("{:.2f}", monthly_cost), currency,
                                     renews_on.empty() ? Value() : Value(renews_on), panel_url, notes, aws_region};

        try
        {
            if (!id.empty())
            {
                values.insert(values.begin(), id);

                if (!is_uuid(id) || database.query("UPDATE servers SET name = $2, provider = $3, region = $4, address = $5, monthly_cost = $6::numeric, currency = $7, "
                                                   "renews_on = $8::date, panel_url = $9, notes = $10, aws_region = $11 WHERE id = $1 RETURNING id",
                                                   values)
                                        .empty())
                {
                    return error_response(404, "not_found");
                }
            }
            else
            {
                database.query("INSERT INTO servers (name, provider, region, address, monthly_cost, currency, renews_on, panel_url, notes, aws_region) "
                               "VALUES ($1, $2, $3, $4, $5::numeric, $6, $7::date, $8, $9, $10)",
                               values);
            }
        }
        catch (const ansekai::db::DatabaseError &)
        {
            return error_response(400, "invalid_date"); // Like 2026-02-31, the only thing left that PostgreSQL refuses
        }

        return {.body = overview(database).dump()};
    }

    Response remove(const Request &request, bool listing)
    {
        Response refused;
        auto body = admin_body(request, refused);

        if (!body)
        {
            return refused;
        }

        std::string id = text_field(*body, "id");
        auto &database = ansekai::db::thread_connection();

        if (!is_uuid(id) || database.query(listing ? "DELETE FROM store_listings WHERE id = $1 RETURNING id" : "DELETE FROM servers WHERE id = $1 RETURNING id", {id}).empty())
        {
            return error_response(404, "not_found");
        }

        if (listing)
        {
            ansekai::site::alerts::clear("store " + id);
        }

        return {.body = overview(database).dump()};
    }

    // Look now instead of at the next turn, AWS only when the last ask is an hour old
    Response check_now(const Request &request)
    {
        Response refused;

        if (!admin_body(request, refused))
        {
            return refused;
        }

        auto &database = ansekai::db::thread_connection();

        check_stores(database);

        if (costs_due(database, kCostsByHandSeconds))
        {
            check_costs(database);
        }

        return {.body = overview(database).dump()};
    }
} // namespace

/**
 * Remember the key of AWS and how often to look
 */
void ansekai::site::operations::configure(const core::Config &config)
{
    options.key_id = config.aws_access_key_id;
    options.secret = config.aws_secret_access_key;
    options.fake = config.operations_url;
    options.every = std::chrono::seconds(config.operations_seconds);
    options.costs_seconds = config.costs_seconds;
    options.grace_seconds = config.store_grace_seconds;

    while (options.fake.ends_with('/'))
    {
        options.fake.pop_back();
    }
}

/**
 * Look at the stores and the costs while the server runs, only on the main
 */
void ansekai::site::operations::run(std::stop_token stop)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    auto next_stores = std::chrono::steady_clock::now();
    auto tick = std::min<std::chrono::seconds>(kTick, options.every);

    do
    {
        if (ansekai::site::settings()->role != "main")
        {
            continue;
        }

        try
        {
            auto &database = ansekai::db::thread_connection();

            if (std::chrono::steady_clock::now() >= next_stores)
            {
                next_stores = std::chrono::steady_clock::now() + options.every;
                check_stores(database);
            }

            // Kept in the database, a restart doesn't ask AWS again
            if (costs_due(database, options.costs_seconds))
            {
                check_costs(database);
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "looking at the stores and the costs failed: " << error.what() << std::endl;
        }
    } while (!wake.wait_for(lock, stop, tick, [] { return false; }));
}

/**
 * Add the routes of the Operations page
 */
void ansekai::site::operations::add_routes(Router &router)
{
    router.add("GET", "/api/admin/operations", show, RouteMode::Blocking);
    router.add("POST", "/api/admin/operations/listings", save_listing, RouteMode::Blocking);
    router.add("POST", "/api/admin/operations/listings/delete", [](const Request &request) { return remove(request, true); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/operations/servers", save_server, RouteMode::Blocking);
    router.add("POST", "/api/admin/operations/servers/delete", [](const Request &request) { return remove(request, false); }, RouteMode::Blocking);
    router.add("POST", "/api/admin/operations/check", check_now, RouteMode::Blocking);
}
