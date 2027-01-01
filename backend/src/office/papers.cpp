#include "ansekai/office/papers.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/limits/limits.hpp"
#include "ansekai/network/gossip.hpp"
#include "ansekai/network/network.hpp"
#include "ansekai/office/log.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/site/secrets.hpp"

#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::http::error_response;
using ansekai::http::Request;
using ansekai::http::Response;
using ansekai::http::RouteMode;
using ansekai::office::papers::Answer;
using ansekai::office::rules::Paper;
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
namespace rules = ansekai::office::rules;

/**
 * Constants
 */
constexpr std::string_view kKeyHeader = "X-Ansekai-Network-Key";
constexpr std::string_view kRoute = "/api/network/office/state";
constexpr long kConnectSeconds = 3;
constexpr long kAskSeconds = 6;              // All members are asked at once, one that hangs keeps a start and a charge no longer than this
constexpr std::size_t kMaxBody = 16 * 1024;  // Bytes of a question
constexpr std::size_t kMaxAnswer = 1 << 20;  // And of an answer, with every name that was taken out
constexpr int64_t kMaxProofAge = 60;         // Seconds, like every other call between members
constexpr int kKeepRuns = 8;                 // Starts this server remembers of itself
constexpr int kSilentPeriods = 3;            // Questions a main may miss before another start of it is believed
constexpr int kSettlePeriods = 2;            // How long a main charges nothing after its start, a second machine asks once in each of them
constexpr int kTellAfter = 10;               // Periods without enough answers before the admins hear of it

// Whoever has the key of the network isn't counted, this is for strangers: each question costs a signature
constexpr ansekai::limits::Rule kStrangers{ansekai::limits::Scope::SameIp, 60, 30, 0};

namespace
{
    struct Held
    {
        Paper paper;
        std::string body;
        std::string signature;
        std::string private_key; // Only of a paper that names this server
    };

    // Who this server is, read from the database itself: the settings of the site may need a migration that didn't run yet
    struct Self
    {
        bool in_network = false;
        bool main = false;
        std::string name;
        std::string network;
        std::string member_private;
        std::string network_key; // As the others ask for it
        std::vector<std::pair<std::string, bool>> members; // All but this one, and whether it counts
    };

    std::filesystem::path root_key_file;
    std::filesystem::path money_file;
    std::chrono::seconds period(60);
    Clock::time_point started = Clock::now();
    std::string run; // Of this start

    std::mutex mutex; // Of everything below
    std::optional<Held> highest;
    std::optional<Held> mine;
    std::set<std::string, std::less<>> told; // Members that know the paper of this server
    std::vector<std::string> runs_before; // The newest first
    std::string closed_why;
    bool serving = false; // Past the start: stepping down ends the process then
    rules::Runs main_runs; // As this node hears the main
    int64_t main_heard_at = 0;

    std::atomic<bool> stepped_down = false;
    std::atomic<bool> has_others = false; // A main with other members. A node and a server on its own have nobody to ask
    std::atomic<Clock::rep> yes_at = 0;   // When a member said yes last
    int short_of_answers = 0;             // Rounds in a row, of the one thread that looks around

    std::string closed_now()
    {
        std::scoped_lock lock(mutex);

        return closed_why;
    }

    int64_t number_now()
    {
        std::scoped_lock lock(mutex);

        return mine ? mine->paper.number : 1;
    }

    int64_t now_seconds()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string text(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    std::optional<int64_t> whole(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    std::vector<std::string> texts(const json &body, const char *name, std::size_t most)
    {
        std::vector<std::string> list;

        if (body.is_object() && body.contains(name) && body[name].is_array())
        {
            for (const auto &item : body[name])
            {
                if (item.is_string() && list.size() < most)
                {
                    list.push_back(item.get<std::string>());
                }
            }
        }

        return list;
    }

    // The raw key in root.pub as hex, empty when there is none. Read each time: the owner may put it there while this server runs
    std::string root_key()
    {
        std::ifstream file(root_key_file);
        std::stringstream read;
        std::string raw(32, '\0');
        std::size_t size = raw.size();

        read << file.rdbuf();

        std::string pem = read.str();
        std::unique_ptr<BIO, decltype(&BIO_free)> source(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(pem.empty() || !source ? nullptr : PEM_read_bio_PUBKEY(source.get(), nullptr, nullptr, nullptr), EVP_PKEY_free);

        if (!key || EVP_PKEY_get_id(key.get()) != EVP_PKEY_ED25519 || EVP_PKEY_get_raw_public_key(key.get(), reinterpret_cast<unsigned char *>(raw.data()), &size) != 1)
        {
            return "";
        }

        std::string hex;

        for (unsigned char byte : raw)
        {
            hex += std::format("{:02x}", byte);
        }

        return hex;
    }

    // Before the first start of this build nothing of the office is there
    bool has_tables(Database &database)
    {
        return *database.query("SELECT to_regclass('office.papers') IS NOT NULL").front()[0] == "t";
    }

    Self look(Database &database)
    {
        Self self;

        if (*database.query("SELECT to_regclass('network_members') IS NOT NULL AND EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
                            "AND table_name = 'site_settings' AND column_name = 'member_private')")
                 .front()[0] != "t")
        {
            return self;
        }

        auto rows = database.query("SELECT role, node_name, network_id, member_private, network_secret FROM site_settings WHERE setup_done AND network_id <> ''");

        if (rows.empty())
        {
            return self;
        }

        const auto &row = rows.front();

        self.in_network = true;
        self.main = *row[0] == "main";
        self.name = *row[1];
        self.network = *row[2];
        self.member_private = ansekai::site::secrets::open(*row[3]);
        self.network_key = "ansekai-net:" + self.network + ":" + ansekai::site::secrets::open(*row[4]);

        // On a main only a server it let in itself counts, it has a secret then. Gossip brings a name as well, with what the key of the tickets signed: whoever has an
        // older copy of the main has that key
        for (const auto &member : database.query("SELECT name, secret <> '' OR $2 FROM network_members WHERE name <> $1 ORDER BY name", {self.name, self.main ? "f" : "t"}))
        {
            self.members.emplace_back(*member[0], *member[1] == "t");
        }

        return self;
    }

    std::string question_text(const std::string &network, const std::string &receiver, int64_t number, const std::string &asking, const std::vector<std::string> &before, int64_t time)
    {
        std::string text = "office-state\n" + network + "\n" + receiver + "\n" + std::to_string(number) + "\n" + asking + "\n";

        for (const std::string &one : before)
        {
            text += one + ",";
        }

        return text + "\n" + std::to_string(time);
    }

    // A main that isn't one anymore. While it serves it ends like on SIGTERM, so the rooms here save what they hold; its next start stays closed. The caller has
    // the lock
    void step_down(const Paper &paper)
    {
        closed_why = std::format("another machine is the main since number {}, made at {} UTC", paper.number, std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::sys_seconds(std::chrono::seconds(paper.made_at))));
        stepped_down = true;
        std::cerr << "this server is closed: " << closed_why << std::endl;

        if (serving)
        {
            kill(getpid(), SIGTERM);
        }
    }

    // Keep a paper in memory when it is newer than the one there. The caller has the lock
    void hold(const Held &held, bool main)
    {
        if (!held.private_key.empty() && (!mine || rules::newer(held.paper, mine->paper)))
        {
            mine = held;
        }

        if (!highest || rules::newer(held.paper, highest->paper))
        {
            highest = held;
            main_runs = {};
        }

        if (main && closed_why.empty() && (!mine || highest->paper.key != mine->paper.key))
        {
            step_down(highest->paper);
        }
    }

    // A paper of this network that the root key signed, for its main
    std::optional<Paper> good_paper(const std::string &body, const std::string &signature, const std::string &network, const std::string &main_name)
    {
        auto paper = rules::read_paper(body);
        std::string root = paper ? root_key() : "";

        return paper && !root.empty() && paper->network == network && paper->name == main_name && ansekai::auth::verify_signature(root, body, signature) ? paper : std::nullopt;
    }

    std::string main_name_of(Database &database, const Self &self)
    {
        auto rows = self.main ? ansekai::db::Rows{} : database.query("SELECT name FROM network_members WHERE role = 'main' LIMIT 1");

        return self.main ? self.name : rows.empty() ? "" : *rows.front()[0];
    }

    void take_shown(Database &database, const Self &self, const json &shown)
    {
        std::string body = text(shown, "paper");
        std::string signature = text(shown, "signature");

        {
            std::scoped_lock lock(mutex);

            // Most questions bring the one that is known
            if (body.empty() || (highest && highest->body == body))
            {
                return;
            }
        }

        auto paper = good_paper(body, signature, self.network, main_name_of(database, self));

        {
            std::scoped_lock lock(mutex);

            if (!paper || (highest && !rules::newer(*paper, highest->paper)))
            {
                return;
            }
        }

        if (has_tables(database))
        {
            database.query("INSERT INTO office.papers (number, made_at, key, body, signature) VALUES ($1, $2, $3, $4, $5) ON CONFLICT DO NOTHING",
                           {std::to_string(paper->number), std::to_string(paper->made_at), paper->key, body, signature});
        }

        std::cerr << "the main of this network has the number " << paper->number << " now" << std::endl;

        std::scoped_lock lock(mutex);

        hold({*paper, body, signature, ""}, self.main);
    }

    struct Reply
    {
        long status = 0;
        std::string body;
    };

    // Over HTTPS to the name of the member and never over the connections between members: those need the key of gossip, which an old main doesn't have anymore
    Reply post(const std::string &member, const std::string &body, const std::string &network_key)
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        curl_slist *list = curl_slist_append(nullptr, "Content-Type: application/json");

        list = curl_slist_append(list, (std::string(kKeyHeader) + ": " + network_key).c_str());

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
        std::string url = ansekai::network::url_of(member) + std::string(kRoute);
        ansekai::http::Collected collected{.body = "", .limit = kMaxAnswer};
        Reply reply;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, kConnectSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, kAskSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https,http");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &collected);

        if (curl_easy_perform(curl.get()) == CURLE_OK)
        {
            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &reply.status);
            reply.body = std::move(collected.body);
        }

        return reply;
    }

    json shown_json()
    {
        std::scoped_lock lock(mutex);

        return highest ? json{{"paper", highest->body}, {"signature", highest->signature}} : json(nullptr);
    }

    // The question to one member. A main proves that it is this one, so nobody else can speak for it; a node only shows the paper it knows
    json question(const Self &self, const std::string &member)
    {
        json body = shown_json();
        std::scoped_lock lock(mutex);

        body = body.is_object() ? body : json::object();
        body["network"] = self.network;

        if (!self.main)
        {
            return body;
        }

        int64_t number = mine ? mine->paper.number : 1;
        int64_t time = now_seconds();
        std::string key = mine ? mine->private_key : self.member_private;

        body.update({{"name", self.name}, {"number", number}, {"run", run}, {"before", runs_before}, {"time", time}});
        body["proof"] = key.empty() ? "" : ansekai::auth::sign(key, question_text(self.network, member, number, run, runs_before, time));

        return body;
    }

    rules::Said read_answer(const Reply &reply, json &body)
    {
        rules::Said said;

        // A member of a release before this knows no such route
        said.older = reply.status == 404;
        body = reply.status == 200 ? ansekai::core::parse_json(reply.body) : json();
        said.answered = said.older || body.is_object();
        said.proven = body.is_object() && body.value("proven", json(false)) == json(true);
        said.twice = body.is_object() && body.value("twice", json(false)) == json(true);
        said.number = whole(body, "number").value_or(0);

        return said;
    }

    // Which members know the paper of this main, from what each said now
    void learn_told(Database &database, const std::vector<Answer> &answers)
    {
        std::optional<Held> own;

        {
            std::scoped_lock lock(mutex);

            own = mine;
        }

        if (!own)
        {
            return;
        }

        for (const Answer &answer : answers)
        {
            bool knows = answer.said.number == own->paper.number && text(answer.body, "paper") == own->body;
            bool changed = false;

            {
                std::scoped_lock lock(mutex);

                changed = answer.said.answered && told.contains(answer.member) != knows;
            }

            if (!changed)
            {
                continue;
            }

            database.query(knows ? "INSERT INTO office.told (name, number) VALUES ($1, $2) ON CONFLICT (name) DO UPDATE SET number = EXCLUDED.number"
                                 : "DELETE FROM office.told WHERE name = $1 AND $2::bigint > 0",
                           {answer.member, std::to_string(own->paper.number)});

            std::scoped_lock lock(mutex);

            knows ? static_cast<void>(told.insert(answer.member)) : static_cast<void>(told.erase(answer.member));
        }
    }

    // The admins hear that nothing is charged only once it lasts, a server that restarts is away for a moment
    void tell_admins(int members, int yes, const std::string &twice)
    {
        short_of_answers = rules::may_charge(members, yes) ? 0 : short_of_answers + 1;

        if (!twice.empty())
        {
            ansekai::site::alerts::raise("office twice", "Two machines run as the main of this network",
                                         twice + " hears two of them, like this one and a copy of its disk. Nothing is charged until one of them is off for some minutes");
        }
        else
        {
            ansekai::site::alerts::clear("office twice");
        }

        if (short_of_answers >= kTellAfter && twice.empty())
        {
            ansekai::site::alerts::raise("office answers", "Too few servers say that this is the main",
                                         std::format("{} of {} answered well. No card is charged until more than half of them do. Take out a server that is gone for good, and look at the clock of this one: a minute off is too much", yes, members));
        }
        else if (short_of_answers == 0)
        {
            ansekai::site::alerts::clear("office answers");
        }
    }

    int yes_of(const std::vector<Answer> &answers)
    {
        int64_t number = number_now();

        return static_cast<int>(std::ranges::count_if(answers, [number](const Answer &answer) { return answer.counts && rules::says_yes(answer.said, number); }));
    }

    int members_of(const std::vector<Answer> &answers)
    {
        return static_cast<int>(std::ranges::count_if(answers, &Answer::counts));
    }

    // Ask every other member at once
    std::vector<Answer> ask(Database &database)
    {
        Self self = look(database);
        std::vector<std::future<Reply>> asked;
        std::vector<Answer> answers;

        has_others = self.main && std::ranges::any_of(self.members, [](const auto &member) { return member.second; });

        for (const auto &[member, counts] : self.members)
        {
            asked.push_back(std::async(std::launch::async, post, member, question(self, member).dump(), self.network_key));
        }

        for (std::size_t index = 0; index < asked.size(); index++)
        {
            Answer answer{self.members[index].first, self.members[index].second, {}, json()};

            answer.said = read_answer(asked[index].get(), answer.body);

            if (answer.said.answered && !answer.said.older)
            {
                take_shown(database, self, answer.body);
            }

            answers.push_back(std::move(answer));
        }

        if (!self.main || !closed_now().empty())
        {
            return answers;
        }

        if (yes_of(answers) > 0)
        {
            yes_at = Clock::now().time_since_epoch().count();
        }

        if (has_tables(database))
        {
            learn_told(database, answers);
        }

        return answers;
    }

    // --- the file beside the database

    json read_money_file()
    {
        std::ifstream file(money_file);
        std::stringstream read;

        read << file.rdbuf();

        return ansekai::core::parse_json(read.str());
    }

    // Replaced in one rename and on the disk before that: it is what tells an older database from a newer one after a cut
    void write_money_file(const json &value)
    {
        if (money_file.empty())
        {
            return;
        }

        std::string part = money_file.string() + ".part";
        std::string text = value.dump();
        std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(part.c_str(), "w"), std::fclose);

        if (!file || std::fwrite(text.data(), 1, text.size(), file.get()) != text.size() || std::fflush(file.get()) != 0 || fsync(fileno(file.get())) != 0)
        {
            return;
        }

        std::error_code error;

        file.reset();
        std::filesystem::permissions(part, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
        std::filesystem::rename(part, money_file, error);
    }

    // --- the answer

    // Does a question come from the main of now. With a paper its key says so, without one the key the main signs with as a member
    bool from_main(const json &body, const std::string &network, const std::string &own_name)
    {
        int64_t time = whole(body, "time").value_or(0);
        int64_t number = whole(body, "number").value_or(0);
        std::string name = text(body, "name");
        std::string key;
        bool known = false;

        {
            std::scoped_lock lock(mutex);

            known = highest.has_value();
            key = known && highest->paper.number == number && highest->paper.name == name ? highest->paper.key : "";
        }

        if (!known && number == 1 && !ansekai::db::thread_connection().query("SELECT 1 FROM network_members WHERE name = $1 AND role = 'main'", {name}).empty())
        {
            key = ansekai::network::member_key(name);
        }

        return !key.empty() && std::abs(time - now_seconds()) <= kMaxProofAge &&
               ansekai::auth::verify_signature(key, question_text(network, own_name, number, text(body, "run"), texts(body, "before", kKeepRuns), time), text(body, "proof"));
    }

    // Whoever asks learns which paper is the highest here, it is no secret and an old main has no key anymore to ask with. Who was taken out and when the main
    // was heard is for whoever has the key of the network
    Response state(const Request &request)
    {
        static ansekai::limits::Limiter limiter;
        bool member = ansekai::network::is_network_key(request.header(kKeyHeader));

        if (!member && limiter.check("office", {.rules = {kStrangers}, .allow = {}, .block = {}}, request.peer).status != 0)
        {
            return error_response(429, "too_many_requests");
        }

        auto &database = ansekai::db::thread_connection();
        json body = request.body.size() <= kMaxBody ? ansekai::core::parse_json(request.body) : json();
        Self self = look(database);

        if (!body.is_object() || !self.in_network)
        {
            return error_response(400, "invalid_request");
        }

        if (text(body, "network") != self.network)
        {
            return error_response(409, "another_network");
        }

        take_shown(database, self, body);

        bool proven = !self.main && from_main(body, self.network, self.name);
        json answer = shown_json();

        answer = answer.is_object() ? answer : json{{"paper", nullptr}, {"signature", nullptr}};

        {
            std::scoped_lock lock(mutex);

            answer["number"] = highest ? highest->paper.number : 1;
            answer["proven"] = proven;

            if (proven)
            {
                main_heard_at = now_seconds();
                answer["twice"] = rules::heard_twice(main_runs, text(body, "run"), texts(body, "before", kKeepRuns), main_heard_at, period.count() * kSilentPeriods);
            }
        }

        if (!member && !proven)
        {
            return {.body = answer.dump()};
        }

        json out = json::array();
        json members = json::array();
        auto health = ansekai::network::gossip::health();
        int64_t heard = 0;

        for (const auto &row : database.query("SELECT name FROM network_removed ORDER BY removed_at"))
        {
            out.push_back(*row[0]);
        }

        for (const auto &row : database.query("SELECT name, role FROM network_members ORDER BY name"))
        {
            members.push_back(*row[0]);

            if (auto found = health.find(*row[0]); *row[1] == "main" && found != health.end())
            {
                heard = found->second.last_seen / 1000;
            }
        }

        {
            std::scoped_lock lock(mutex);

            heard = std::max(heard, main_heard_at);
        }

        auto back = database.query("SELECT came_back FROM office.here").front()[0];

        answer.update({{"name", self.name},
                       {"role", self.main ? "main" : "node"},
                       {"heardAt", self.main || heard == 0 ? json(nullptr) : json(heard)},
                       {"out", out},
                       {"members", members},
                       {"cameBack", back ? json(std::stoll(*back)) : json(nullptr)}});

        return {.body = answer.dump()};
    }
} // namespace

/**
 * The number of the office
 */
int64_t ansekai::office::number(Database &database)
{
    // The papers of others count on a node and not on a main: an old one stays what it was
    return std::stoll(*database.query("SELECT GREATEST((SELECT number FROM office.here), COALESCE((SELECT max(number) FROM office.papers WHERE private_key <> '' "
                                      "OR EXISTS (SELECT 1 FROM site_settings WHERE role = 'node')), 1))")
                           .front()[0]);
}

/**
 * Remember where the files are
 */
void ansekai::office::papers::configure(const core::Config &config)
{
    root_key_file = config.root_key_path;
    money_file = config.office_path;
    period = std::chrono::seconds(config.office_check_seconds);
    started = Clock::now();
    run = ansekai::auth::random_token(8);
}

/**
 * Ask before anything opens
 */
void ansekai::office::papers::start(Database &database)
{
    Self self = look(database);

    if (self.in_network && has_tables(database))
    {
        json file = read_money_file();

        // This server went on under a paper that the database doesn't know: it is an older one of this very machine, and it stays the main
        if (self.main && text(file, "network") == self.network && !text(file, "key").empty() && good_paper(text(file, "paper"), text(file, "signature"), self.network, self.name))
        {
            auto paper = rules::read_paper(text(file, "paper"));

            database.query("INSERT INTO office.papers (number, made_at, key, body, signature, private_key) VALUES ($1, $2, $3, $4, $5, $6) "
                           "ON CONFLICT (number, made_at, key) DO UPDATE SET private_key = EXCLUDED.private_key WHERE office.papers.private_key = ''",
                           {std::to_string(paper->number), std::to_string(paper->made_at), paper->key, text(file, "paper"), text(file, "signature"), text(file, "key")});
        }

        for (const auto &row : database.query("SELECT body, signature, private_key FROM office.papers ORDER BY number, made_at, key"))
        {
            if (auto paper = rules::read_paper(*row[0]))
            {
                std::scoped_lock lock(mutex);

                // On a main only once all are read, one of its own may come after another
                hold({*paper, *row[0], *row[1], ansekai::site::secrets::open(*row[2])}, false);
            }
        }

        std::scoped_lock lock(mutex);

        for (const auto &row : database.query("SELECT t.name FROM office.told t WHERE t.number = $1", {std::to_string(mine ? mine->paper.number : 0)}))
        {
            told.insert(*row[0]);
        }

        auto before = ansekai::core::parse_json(*database.query("SELECT to_json(runs)::text FROM office.here").front()[0]);

        runs_before = texts(json{{"runs", before}}, "runs", kKeepRuns);

        if (self.main && highest && (!mine || highest->paper.key != mine->paper.key))
        {
            step_down(highest->paper);
        }
    }

    if (self.in_network && closed().empty())
    {
        note_start(database);
        ::ask(database);
    }

    std::scoped_lock lock(mutex);

    serving = true;
}

void ansekai::office::papers::note_start(Database &database)
{
    if (has_tables(database))
    {
        database.query("UPDATE office.here SET runs = (array_prepend($1, runs))[1:$2::int] WHERE $1 <> ALL (runs)", {run, std::to_string(kKeepRuns)});
    }
}

std::chrono::seconds ansekai::office::papers::every()
{
    return period;
}

bool ansekai::office::papers::is_closed()
{
    return stepped_down;
}

std::string ansekai::office::papers::closed()
{
    std::scoped_lock lock(mutex);

    return closed_why;
}

bool ansekai::office::papers::may_send()
{
    auto at = yes_at.load();

    return !has_others || (at != 0 && Clock::now().time_since_epoch() - Clock::duration(at) < period * kSilentPeriods);
}

bool ansekai::office::papers::may_charge(Database &database)
{
    if (has_others && Clock::now() - started < period * kSettlePeriods)
    {
        return false;
    }

    auto answers = ::ask(database);

    return closed().empty() && rules::may_charge(members_of(answers), yes_of(answers));
}

/**
 * Ask, and tell the admins what is wrong
 */
std::vector<Answer> ansekai::office::papers::look_around(Database &database)
{
    auto answers = ::ask(database);

    if (has_others && closed().empty())
    {
        auto twice = std::ranges::find_if(answers, [](const Answer &answer) { return answer.counts && answer.said.twice; });

        tell_admins(members_of(answers), yes_of(answers), twice == answers.end() ? "" : twice->member);
    }

    return answers;
}

/**
 * The keys of orders
 */
std::string ansekai::office::papers::signing_key(const std::string &member)
{
    std::scoped_lock lock(mutex);

    return mine && (told.contains(member) || member == mine->paper.name) ? mine->private_key : "";
}

void ansekai::office::papers::forget(Database &database, const std::string &member)
{
    database.query("DELETE FROM office.told WHERE name = $1", {member});

    std::scoped_lock lock(mutex);

    told.erase(member);
}

std::string ansekai::office::papers::order_key()
{
    std::scoped_lock lock(mutex);

    return highest ? highest->paper.key : "";
}

json ansekai::office::papers::proof_of(const std::string &text)
{
    std::scoped_lock lock(mutex);

    return mine ? json{{"number", mine->paper.number}, {"signature", ansekai::auth::sign(mine->private_key, "office-word\n" + text)}} : json(nullptr);
}

bool ansekai::office::papers::proven(const json &proof, const std::string &text)
{
    std::string key = order_key();

    return key.empty() || ansekai::auth::verify_signature(key, "office-word\n" + text, ::text(proof, "signature"));
}

/**
 * Papers that are shown
 */
json ansekai::office::papers::shown()
{
    return shown_json();
}

void ansekai::office::papers::hear(const json &paper)
{
    auto &database = ansekai::db::thread_connection();
    Self self = look(database);

    if (self.in_network)
    {
        take_shown(database, self, paper);
    }
}

bool ansekai::office::papers::has_root_key()
{
    return !root_key().empty();
}

/**
 * Take the paper of this server
 */
void ansekai::office::papers::take(Database &database, const std::string &body, const std::string &signature, const std::string &private_key)
{
    Self self = look(database);
    auto paper = good_paper(body, signature, self.network, self.name);

    if (!self.in_network || !self.main)
    {
        throw std::runtime_error("this database is not of a main");
    }

    if (!paper)
    {
        throw std::runtime_error(std::format("the paper isn't signed by the key in {}, or it is of another network or another main than {}", root_key_file.string(), self.name));
    }

    if (!ansekai::auth::verify_signature(paper->key, body, ansekai::auth::sign(private_key, body)))
    {
        throw std::runtime_error("the key beside the paper isn't the one the paper names");
    }

    for (const auto &row : database.query("SELECT body FROM office.papers"))
    {
        if (auto other = rules::read_paper(*row[0]); other && !rules::newer(*paper, *other) && *row[0] != body)
        {
            throw std::runtime_error(std::format("the copy knows the number {} already, the paper has {}: make one with a higher number", other->number, paper->number));
        }
    }

    auto head = ansekai::office::log::head(database);

    database.query("INSERT INTO office.papers (number, made_at, key, body, signature, private_key, head) VALUES ($1, $2, $3, $4, $5, $6, $7::jsonb) "
                   "ON CONFLICT (number, made_at, key) DO UPDATE SET private_key = EXCLUDED.private_key",
                   {std::to_string(paper->number), std::to_string(paper->made_at), paper->key, body, signature, ansekai::site::secrets::seal(private_key),
                    head ? ansekai::db::Value(json{{"number", head.number}, {"batch", head.batch}, {"chain", head.chain}}.dump()) : ansekai::db::Value()});
}

/**
 * What happened with money
 */
void ansekai::office::papers::count_money(Database &database)
{
    database.query("UPDATE office.here SET money = money + 1");
}

void ansekai::office::papers::keep_money()
{
    static std::mutex writing;
    std::scoped_lock one(writing);
    auto rows = ansekai::db::thread_connection().query("SELECT h.money, s.network_id FROM office.here h, site_settings s WHERE s.role = 'main'");

    if (rows.empty())
    {
        return;
    }

    json file = {{"money", std::stoll(*rows.front()[0])}, {"network", *rows.front()[1]}};

    {
        std::scoped_lock lock(mutex);

        if (mine)
        {
            file.update({{"paper", mine->body}, {"signature", mine->signature}, {"key", ansekai::site::secrets::seal(mine->private_key)}});
        }
    }

    write_money_file(file);
}

bool ansekai::office::papers::older_database(Database &database)
{
    json file = read_money_file();
    auto rows = database.query("SELECT h.money, s.network_id FROM office.here h, site_settings s WHERE s.role = 'main'");

    return !rows.empty() && text(file, "network") == *rows.front()[1] && whole(file, "money").value_or(0) > std::stoll(*rows.front()[0]);
}

void ansekai::office::papers::take_money(Database &database)
{
    database.query("UPDATE office.here SET money = GREATEST(money, $1::bigint) + 1", {std::to_string(whole(read_money_file(), "money").value_or(0))});
}

/**
 * For the command line
 */
json ansekai::office::papers::said(Database &database)
{
    Self self = look(database);
    json paper = nullptr;
    std::optional<Paper> own;
    std::optional<Paper> top;
    int64_t number = 1;

    if (has_tables(database))
    {
        number = ansekai::office::number(database);

        for (const auto &row : database.query("SELECT body, signature, private_key <> '' FROM office.papers ORDER BY number, made_at, key"))
        {
            if (auto read = rules::read_paper(*row[0]))
            {
                top = read;
                own = *row[2] == "t" ? read : own;
                paper = {{"number", read->number}, {"name", read->name}, {"madeAt", read->made_at}, {"copyAt", read->copy_at ? json(*read->copy_at) : json(nullptr)},
                         {"body", *row[0]}, {"signature", *row[1]}};
            }
        }
    }

    bool closed = self.main && top && (!own || own->key != top->key);

    return {{"number", number},
            {"name", self.name},
            {"role", !self.in_network ? json(nullptr) : json(self.main ? "main" : "node")},
            {"paper", paper},
            {"closed", closed},
            {"why", closed ? json(std::format("another machine is the main since number {}", top->number)) : json(nullptr)}};
}

/**
 * Add the route of the members
 */
void ansekai::office::papers::add_routes(http::Router &router)
{
    router.add("POST", kRoute, state, RouteMode::Blocking);
}
