#include "ansekai/office/rules.hpp"

#include "ansekai/core/json.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <tuple>

/**
 * Usings
 */
using ansekai::office::rules::Games;
using ansekai::office::rules::Paper;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr std::string_view kKind = "ansekai-office"; // The root key signs lists of release keys too, neither passes for the other
constexpr std::size_t kMaxPaper = 2048;              // Bytes
constexpr int64_t kMaxNumber = 1'000'000'000;        // No network has so many, a number near the end of what fits would leave no higher one
constexpr std::size_t kKeySize = 64;
constexpr std::size_t kMostRuns = 32;                // Starts a member remembers

namespace
{
    bool is_hex(const std::string &text, std::size_t size)
    {
        return text.size() == size && std::ranges::all_of(text, [](char letter) { return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f'); });
    }

    std::optional<int64_t> whole(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_number_integer() ? std::optional(field->get<int64_t>()) : std::nullopt;
    }

    std::string text(const json &body, const char *name)
    {
        auto field = body.find(name);

        return field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }
} // namespace

/**
 * Read a paper
 */
std::optional<Paper> ansekai::office::rules::read_paper(std::string_view body)
{
    json read = body.size() <= kMaxPaper ? ansekai::core::parse_json(std::string(body)) : json();

    if (!read.is_object() || text(read, "paper") != kKind)
    {
        return std::nullopt;
    }

    auto number = whole(read, "number");
    auto made_at = whole(read, "madeAt");
    Paper paper{text(read, "network"), text(read, "name"), text(read, "key"), number.value_or(0), made_at.value_or(0), whole(read, "copyAt")};

    if (paper.network.empty() || paper.name.empty() || !is_hex(paper.key, kKeySize) || paper.number < 2 || paper.number > kMaxNumber || paper.made_at <= 0)
    {
        return std::nullopt;
    }

    return paper;
}

bool ansekai::office::rules::newer(const Paper &one, const Paper &other)
{
    return std::tie(one.number, one.made_at, one.key) > std::tie(other.number, other.made_at, other.key);
}

/**
 * Two machines with one disk
 */
bool ansekai::office::rules::heard_twice(Runs &runs, const std::string &run, const std::vector<std::string> &before, int64_t now, int64_t silent)
{
    if (run != runs.now)
    {
        bool quiet = runs.now.empty() || now - runs.heard_at >= silent;

        // One that was replaced and speaks beside the one that did it. It counts again once the other one is gone
        if (!quiet && (runs.over.contains(run) || !std::ranges::contains(before, runs.now)))
        {
            runs.twice_at = now;

            return true;
        }

        if (!runs.now.empty() && runs.over.size() < kMostRuns)
        {
            runs.over.insert(runs.now);
        }

        runs.over.erase(run);
        runs.now = run;
    }

    runs.heard_at = now;

    return runs.twice_at != 0 && now - runs.twice_at < silent * 2;
}

/**
 * The answers of the members
 */
bool ansekai::office::rules::says_yes(const Said &said, int64_t number)
{
    return said.answered && (said.older || (said.proven && !said.twice && said.number <= number));
}

bool ansekai::office::rules::may_send(int members, int yes)
{
    return members == 0 || yes > 0;
}

bool ansekai::office::rules::may_charge(int members, int yes)
{
    return members == 0 || yes * 2 > members;
}

/**
 * The games of the members
 */
Games ansekai::office::rules::compare_games(const std::map<std::string, Known> &here, const std::map<std::string, std::vector<Game>> &there, int64_t since)
{
    Games games;
    std::map<std::string, std::string> keys; // Of every game, here or claimed, and whose it is
    std::map<std::string, std::string> claimed;

    for (const auto &[id, game] : here)
    {
        keys.emplace(game.key, id);
    }

    for (const auto &[server, held] : there)
    {
        std::set<std::string> has;

        for (const Game &game : held)
        {
            auto known = here.find(game.id);

            has.insert(game.id);

            if (known != here.end())
            {
                if (known->second.home == server && game.deleted && !known->second.deleted)
                {
                    games.deleted.emplace(game.id, server);
                }

                continue;
            }

            // Nobody misses a game that was made and deleted since
            if (game.deleted)
            {
                continue;
            }

            if (game.made_at < since)
            {
                games.before.emplace(game.id, server);
                continue;
            }

            auto [first, alone] = claimed.emplace(game.id, server);
            auto [key, free] = keys.emplace(game.key, game.id);

            if (!alone || (!free && key->second != game.id))
            {
                games.twice.insert(game.id);
                games.twice.insert(key->second);
                games.back.erase(game.id);
                games.back.erase(key->second);
            }
            else if (!games.twice.contains(game.id))
            {
                games.back.emplace(game.id, server);
            }
        }

        for (const auto &[id, game] : here)
        {
            if (game.home == server && !game.deleted && !has.contains(id))
            {
                games.missing.emplace(id, server);
            }
        }
    }

    // A key of a game that is here was claimed: the one here has it, only the other is named
    std::erase_if(games.twice, [&here](const std::string &id) { return here.contains(id); });

    return games;
}
