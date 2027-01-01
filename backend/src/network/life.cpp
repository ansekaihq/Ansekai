#include "ansekai/network/life.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/http/response.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/office/papers.hpp"
#include "ansekai/site/site.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kAnswerWithin = 5;            // Seconds, a start waits this long for a name that leads nowhere
constexpr std::size_t kMostAnswer = 8192;    // Bytes, with a paper of the main in it
constexpr std::string_view kGamePort = ":4443"; // Behind Cloudflare 443 of the name isn't this server, the port of the game clients is

namespace
{
    std::atomic<int64_t> own_life = 0;

    std::string signed_text(const std::string &network, const std::string &name, int64_t life)
    {
        return "ansekai-life\n" + network + "\n" + name + "\n" + std::to_string(life);
    }

    // The life of whoever is at the name of this server, 0 when nobody is or when it isn't this server at all
    int64_t life_at(const std::string &url, const ansekai::site::Settings &settings)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        ansekai::http::Collected answer{.body = {}, .limit = kMostAnswer};
        long status = 0;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kAnswerWithin);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);

        if (curl_easy_perform(curl.get()) != CURLE_OK || curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 200)
        {
            return 0;
        }

        json value = ansekai::core::parse_json(answer.body);

        if (!value.is_object() || !value.contains("life") || !value["life"].is_number_integer() || !value.contains("signature") || !value["signature"].is_string())
        {
            return 0;
        }

        // A main that came back out of a copy has new keys, and its paper says the same: the owner signed that
        ansekai::office::papers::hear(value.value("office", json(nullptr)));

        // Only this server has the key, on whichever machine: a name server that lies and a member that was broken into can't stop anybody with this
        auto life = value["life"].get<int64_t>();
        std::string text = signed_text(settings.network_id, settings.node_name, life);

        return ansekai::auth::verify_signature(settings.member_public, text, value["signature"].get<std::string>()) ? life : 0;
    }

    // Is there a later life of this server where its name leads
    bool moved_on()
    {
        auto settings = ansekai::site::settings();

        if (!settings->setup_done || settings->node_name.empty() || settings->member_public.empty())
        {
            return false;
        }

        std::string url = ansekai::network::url_of(settings->node_name);
        std::vector<std::string> ways = {url};

        if (!settings->node_name.contains("://") && !settings->node_name.contains(':'))
        {
            ways.push_back(url + std::string(kGamePort));
        }

        int64_t there = 0;

        for (const std::string &way : ways)
        {
            there = std::max(there, life_at(way + "/api/network/life", *settings));
        }

        // A higher paper was told already
        if (there <= own_life)
        {
            return ansekai::office::papers::is_closed();
        }

        std::cerr << settings->node_name << " runs on another machine since "
                  << std::format("{:%Y-%m-%d %H:%M}", std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::from_time_t(there)))
                  << " UTC: it was moved or brought back there, and this machine is the one of before. It stops here and changes nothing. Delete this machine, it still holds every "
                     "secret of the server"
                  << std::endl;

        return true;
    }
} // namespace

/**
 * Does root say that this machine isn't the server now
 */
bool ansekai::network::life::set_aside(const core::Config &config)
{
    std::error_code error;

    for (auto [name, why] : {std::pair("restoring", "is brought back out of a copy right now and starts once that is done: go on with restore.sh on your computer"),
                             std::pair("moved", "moved to another machine and doesn't run here any more. restore.sh move <name> --back on your computer takes it back")})
    {
        if (auto folder = std::filesystem::path(config.root_path) / name; std::filesystem::exists(folder, error))
        {
            std::cerr << folder.string() << " is there: this server " << why << std::endl;
            return true;
        }
    }

    return false;
}

/**
 * Is there a later life of this server
 */
bool ansekai::network::life::over(db::Database &database)
{
    own_life = std::stoll(*database.query("SELECT life FROM site_settings LIMIT 1").front()[0]);

    return moved_on();
}

/**
 * Add the route that says which life this server is
 */
void ansekai::network::life::add_routes(http::Router &router)
{
    router.add("GET", "/api/network/life", [](const Request &)
    {
        auto settings = ansekai::site::settings();

        if (!settings->setup_done || settings->member_private.empty())
        {
            return error_response(404, "not_found");
        }

        int64_t life = own_life;

        return Response{.body = json{{"name", settings->node_name},
                                     {"life", life},
                                     {"signature", ansekai::auth::sign(settings->member_private, signed_text(settings->network_id, settings->node_name, life))},
                                     {"office", ansekai::office::papers::shown()}}
                                    .dump()};
    });
}

/**
 * Ask again and again
 */
void ansekai::network::life::run(std::stop_token stop, std::chrono::seconds every)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);

    while (!wake.wait_for(lock, stop, every, [] { return false; }) && !stop.stop_requested())
    {
        try
        {
            // Like a stop of systemd: rooms end and what waits is written. The next start asks again before anything else
            if (moved_on())
            {
                ::kill(::getpid(), SIGTERM);
                return;
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "asking for a later life of this server failed: " << error.what() << std::endl;
        }
    }
}
