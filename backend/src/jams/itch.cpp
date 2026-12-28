#include "ansekai/jams/itch.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/http/collect.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

/**
 * Usings
 */
using ansekai::jams::itch::Account;
using ansekai::jams::itch::Jam;
using ansekai::jams::itch::Problem;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kTimeoutSeconds = 10;
constexpr std::size_t kMaxAnswer = 24 * 1024 * 1024;     // The list of a jam with 800 games has 400 KB
constexpr std::size_t kMaxSmallAnswer = 1024 * 1024;     // A page, a token or a profile
constexpr std::chrono::minutes kFresh(2);                // A list is read again after this
constexpr std::chrono::hours kStale(1);                  // An older one still counts while itch.io doesn't answer
constexpr std::chrono::seconds kRestAfterFailure(30);    // Nobody waits for itch.io again right after it didn't answer
constexpr std::string_view kOwnPage = ".itch.io";

namespace
{
    std::string site = "https://itch.io";
    std::string api = "https://api.itch.io";

    // Who sent a game to a jam: the one who uploaded it by number, those who made it with them only by the address of their page
    struct Senders
    {
        std::set<int64_t> ids;
        std::set<std::string> names;
        Clock::time_point read_at;
    };

    std::mutex senders_mutex; // Only for the maps, never held while itch.io is asked
    std::map<int64_t, Senders> senders;
    std::map<int64_t, Clock::time_point> failed;
    std::set<int64_t> reading; // Jams whose list somebody reads right now, the others don't wait for it

    struct Answer
    {
        long status = 0; // Zero when nobody answered
        std::string body;
    };

    std::string escape(const std::string &text)
    {
        std::unique_ptr<char, decltype(&curl_free)> escaped(curl_easy_escape(nullptr, text.c_str(), static_cast<int>(text.size())), curl_free);

        return escaped ? escaped.get() : "";
    }

    // A redirect isn't followed: what is asked for lies on itch.io itself, and nothing that is sent along goes anywhere else
    Answer ask(const std::string &url, std::size_t limit, const std::string &bearer = "", const std::string *form = nullptr)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        curl_slist *lines = curl_slist_append(nullptr, "User-Agent: Ansekai");
        ansekai::http::Collected collected{.body = {}, .limit = limit};
        Answer answer;

        if (!bearer.empty())
        {
            lines = curl_slist_append(lines, ("Authorization: Bearer " + bearer).c_str());
        }

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(lines, curl_slist_free_all);

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kTimeoutSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl.get(), CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &collected);

        if (form)
        {
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, form->c_str());
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(form->size()));
        }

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

    // The name in https://name.itch.io, empty for any other address
    std::string name_in(const std::string &url)
    {
        std::string rest = lower(url);
        std::size_t start = rest.find("://");

        rest = start == std::string::npos ? "" : rest.substr(start + 3);
        rest = rest.substr(0, rest.find('/'));

        return rest.size() > kOwnPage.size() && rest.ends_with(kOwnPage) ? rest.substr(0, rest.size() - kOwnPage.size()) : "";
    }

    // Everybody who sent a game to a jam. The list isn't trusted to look like it does today
    std::optional<Senders> read_senders(int64_t jam_id)
    {
        Answer answer = ask(std::format("{}/jam/{}/entries.json", site, jam_id), kMaxAnswer);
        json list = answer.status == 200 ? ansekai::core::parse_json(answer.body) : json(nullptr);

        if (!list.is_object() || !list.contains("jam_games") || !list["jam_games"].is_array())
        {
            std::cerr << "itch.io didn't give the games of jam " << jam_id << ", status " << answer.status << std::endl;
            return std::nullopt;
        }

        Senders read{.ids = {}, .names = {}, .read_at = Clock::now()};

        for (const auto &entry : list["jam_games"])
        {
            json owner = entry.is_object() && entry.contains("game") && entry["game"].is_object() && entry["game"].contains("user") ? entry["game"]["user"] : json::object();

            read.ids.insert(number_of(owner, "id"));
            read.names.insert(name_in(text_of(owner, "url")));

            for (const auto &other : entry.is_object() && entry.contains("contributors") && entry["contributors"].is_array() ? entry["contributors"] : json::array())
            {
                read.names.insert(name_in(text_of(other, "url")));
            }
        }

        // What had no number or no page of its own is nobody
        read.ids.erase(0);
        read.names.erase("");

        return read;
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

    std::string challenge_of(const std::string &verifier)
    {
        std::array<unsigned char, 32> hash{};
        std::array<unsigned char, 64> text{};
        unsigned int size = 0;

        EVP_Digest(verifier.data(), verifier.size(), hash.data(), &size, EVP_sha256(), nullptr);

        std::string encoded(reinterpret_cast<const char *>(text.data()), static_cast<std::size_t>(EVP_EncodeBlock(text.data(), hash.data(), static_cast<int>(size))));

        std::ranges::replace(encoded, '+', '-');
        std::ranges::replace(encoded, '/', '_');

        return encoded.substr(0, encoded.find('='));
    }
} // namespace

/**
 * Where itch.io is
 */
void ansekai::jams::itch::configure(std::string site_url, std::string api_url)
{
    site = std::move(site_url);
    api = std::move(api_url);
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
    Answer answer = ask(site + "/jam/" + slug, kMaxSmallAnswer);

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
    int64_t id = number_of(facts, "id");
    std::string voting = iso_of(text_of(facts, "voting_end_date"));

    if (id <= 0)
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

    return Jam{id, name.empty() ? slug : name, slug, voting.empty() ? iso_of(text_of(facts, "end_date")) : voting};
}

/**
 * Did an account send a game to a jam
 */
std::optional<bool> ansekai::jams::itch::sent_a_game(int64_t jam_id, const Account &account)
{
    std::unique_lock lock(senders_mutex);
    auto now = Clock::now();
    auto known = senders.find(jam_id);
    bool fresh = known != senders.end() && now - known->second.read_at < kFresh;
    auto rest = failed.find(jam_id);

    // One reads the list for everybody. Whoever asks meanwhile gets the last one, or hears that there is none yet
    if (!fresh && !reading.contains(jam_id) && (rest == failed.end() || now - rest->second > kRestAfterFailure))
    {
        reading.insert(jam_id);
        lock.unlock();

        std::optional<Senders> read;

        try
        {
            read = read_senders(jam_id);
        }
        catch (const std::exception &error)
        {
            std::cerr << "reading the games of jam " << jam_id << " failed: " << error.what() << std::endl;
        }

        lock.lock();
        reading.erase(jam_id);

        if (read)
        {
            failed.erase(jam_id);
            senders.insert_or_assign(jam_id, std::move(*read));
        }
        else
        {
            failed[jam_id] = Clock::now();
        }

        known = senders.find(jam_id);
    }

    if (known == senders.end() || Clock::now() - known->second.read_at > kStale)
    {
        return std::nullopt;
    }

    std::string name = name_in(account.url);

    return known->second.ids.contains(account.id) || (!name.empty() && known->second.names.contains(name));
}

/**
 * The page of itch.io that asks its visitor
 */
std::string ansekai::jams::itch::sign_in_url(const std::string &client_id, const std::string &callback, const std::string &state, const std::string &verifier)
{
    return std::format("{}/user/oauth?client_id={}&scope=profile%3Ame&redirect_uri={}&response_type=code&code_challenge={}&code_challenge_method=S256&state={}", site, escape(client_id),
                       escape(callback), challenge_of(verifier), escape(state));
}

/**
 * Trade the code of the callback for the account
 */
std::optional<Account> ansekai::jams::itch::account_of(const std::string &client_id, const std::string &callback, const std::string &code, const std::string &verifier)
{
    std::string form = std::format("grant_type=authorization_code&code={}&code_verifier={}&redirect_uri={}&client_id={}", escape(code), escape(verifier), escape(callback), escape(client_id));
    Answer traded = ask(api + "/oauth/token", kMaxSmallAnswer, "", &form);
    std::string token = text_of(ansekai::core::parse_json(traded.body), "access_token");

    if (traded.status != 200 || token.empty() || token.find_first_of("\r\n") != std::string::npos)
    {
        std::cerr << "itch.io took no code of a sign in, status " << traded.status << std::endl;
        return std::nullopt;
    }

    Answer profile = ask(api + "/profile", kMaxSmallAnswer, token);
    json body = ansekai::core::parse_json(profile.body);
    json user = body.is_object() && body.contains("user") ? body["user"] : json::object();
    Account account{number_of(user, "id"), text_of(user, "username"), text_of(user, "url")};

    if (profile.status != 200 || account.id <= 0 || account.username.empty() || account.username.size() > 100)
    {
        std::cerr << "itch.io didn't say who signed in, status " << profile.status << std::endl;
        return std::nullopt;
    }

    // The panel links it, so it is a page on itch.io or none
    if (!account.url.starts_with("https://") || name_in(account.url).empty() || account.url.size() > 200)
    {
        account.url = "";
    }

    return account;
}
