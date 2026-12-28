#include "ansekai/jams/itch.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/http/collect.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using ansekai::jams::itch::Jam;
using ansekai::jams::itch::Problem;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kTimeoutSeconds = 10;
constexpr std::size_t kMaxAnswer = 1024 * 1024; // A page

namespace
{
    std::string site = "https://itch.io";

    struct Answer
    {
        long status = 0; // Zero when nobody answered
        std::string body;
    };

    // A redirect isn't followed: what is asked for lies on itch.io itself
    Answer ask(const std::string &url)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        curl_slist *lines = curl_slist_append(nullptr, "User-Agent: Ansekai");
        ansekai::http::Collected collected{.body = {}, .limit = kMaxAnswer};
        Answer answer;

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(lines, curl_slist_free_all);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl.get(), CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &collected);

        if (curl_easy_perform(curl.get()) == CURLE_OK)
        {
            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &answer.status);
            answer.body = std::move(collected.body);
        }

        return answer;
    }

    std::string text_of(const json &value, const char *name)
    {
        auto field = value.is_object() ? value.find(name) : value.end();

        return value.is_object() && field != value.end() && field->is_string() ? field->get<std::string>() : "";
    }

    int64_t number_of(const json &value, const char *name)
    {
        auto field = value.is_object() ? value.find(name) : value.end();

        return value.is_object() && field != value.end() && field->is_number_integer() ? field->get<int64_t>() : 0;
    }

    std::string lower(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](char letter) { return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter + 32) : letter; });

        return text;
    }

    // The few signs a title of a page is written with
    std::string unescaped(std::string text)
    {
        constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kSigns = {{{"&#039;", "'"}, {"&#39;", "'"}, {"&quot;", "\""}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}}};

        for (const auto &[written, sign] : kSigns)
        {
            for (std::size_t at = text.find(written); at != std::string::npos; at = text.find(written, at + sign.size()))
            {
                text.replace(at, written.size(), sign);
            }
        }

        return text;
    }

    // A time like 2028-02-01 22:59:59, itch.io writes them in UTC
    std::string iso_of(const std::string &time)
    {
        bool looks = time.size() == 19 && time[4] == '-' && time[7] == '-' && time[10] == ' ' && time[13] == ':' && time[16] == ':';

        return looks ? time.substr(0, 10) + "T" + time.substr(11) + "Z" : "";
    }
} // namespace

/**
 * Where itch.io is
 */
void ansekai::jams::itch::configure(std::string site_url)
{
    site = std::move(site_url);
}

/**
 * The name of a jam in its address
 */
std::string ansekai::jams::itch::slug_of(const std::string &page)
{
    std::string address = lower(page);

    for (std::string_view start : {"https://", "http://", "www."})
    {
        address = address.starts_with(start) ? address.substr(start.size()) : address;
    }

    if (!address.starts_with("itch.io/jam/"))
    {
        return "";
    }

    std::string slug = address.substr(std::string_view("itch.io/jam/").size());

    slug = slug.substr(0, slug.find_first_of("/?#"));

    bool clean = !slug.empty() && slug.size() <= 120 && std::ranges::all_of(slug, [](char sign) { return (sign >= 'a' && sign <= 'z') || (sign >= '0' && sign <= '9') || sign == '-' || sign == '_'; });

    return clean ? slug : "";
}

/**
 * Read the page of a jam
 */
std::expected<Jam, Problem> ansekai::jams::itch::look(const std::string &slug)
{
    Answer answer = ask(site + "/jam/" + slug);

    if (answer.status == 0 || answer.status == 429 || answer.status >= 500)
    {
        return std::unexpected(Problem::Unreachable);
    }

    if (answer.status == 401 || answer.status == 403)
    {
        return std::unexpected(Problem::Blocked);
    }

    // The page starts its script with what the jam is
    constexpr std::string_view kStart = "I.ViewJam(";
    std::size_t script = answer.status == 200 ? answer.body.find(kStart) : std::string::npos;
    std::size_t open = script == std::string::npos ? script : answer.body.find('{', script);
    std::size_t close = open == std::string::npos ? open : answer.body.find('}', open);

    if (close == std::string::npos || open - script > 200 || close - open > 4000)
    {
        return std::unexpected(Problem::NotAJam);
    }

    json facts = ansekai::core::parse_json(answer.body.substr(open, close - open + 1));
    std::string voting = iso_of(text_of(facts, "voting_end_date"));

    if (number_of(facts, "id") <= 0)
    {
        return std::unexpected(Problem::NotAJam);
    }

    std::size_t title = answer.body.find("<title>");
    std::size_t title_end = title == std::string::npos ? title : answer.body.find("</title>", title);
    std::string name = title_end == std::string::npos ? "" : unescaped(answer.body.substr(title + 7, title_end - title - 7));

    if (std::size_t brand = name.rfind(" - itch.io"); brand != std::string::npos)
    {
        name.resize(brand);
    }

    return Jam{name.empty() ? slug : name, slug, voting.empty() ? iso_of(text_of(facts, "end_date")) : voting};
}
