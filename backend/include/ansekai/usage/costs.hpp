#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"
#include "ansekai/usage/usage.hpp"

#include <nlohmann/json_fwd.hpp>

#include <map>
#include <string>
#include <vector>

// The page Costs of the panel: what each game and each service cost in a month, and on which day. The bill doesn't read any of it, it has the months
namespace ansekai::usage::costs
{
    // What a game used in some time, loops and rooms apart
    struct Parts
    {
        Use use; // Its ticks, their time and their memory are the ones of loops
        double room_ticks = 0;
        double room_cpu_micros = 0;
        double room_byte_seconds = 0;
        double mixed_ticks = 0; // From before the two were counted apart
        double mixed_cpu_micros = 0;
        double mixed_byte_seconds = 0;

        Parts operator+(const Parts &other) const;
        bool any() const;
    };

    // One game in one month
    struct GameUse
    {
        Use month;                 // Everything, loops and rooms together
        std::map<int, Parts> days; // By the day of the month, only those with something on them
    };

    // Add what a game used since the last time to its day, in the transaction that adds it to its month
    void add_day(db::Database &database, const std::string &game_id, const Traffic &traffic);

    // The games of an account on this server
    std::map<std::string, GameUse> use_of(db::Database &database, const std::string &account, const std::string &month);

    // The same as other servers tell it, and back. Whatever a server says, no number is below zero and no day outside of a month
    nlohmann::json use_json(const std::map<std::string, GameUse> &games);
    std::map<std::string, GameUse> use_from(const nlohmann::json &body);

    // Dollars for each of the services: rooms, plugins, realtime, files, loops, and mixed for loops and rooms from before they were apart
    nlohmann::json services_json(const Parts &parts, double paid_runs);

    // The runs above the ones a plan includes, for each game and each day, day 0 is what no day is known of. The plan pays for the first ones of the month,
    // whichever game made them; on the day it is used up each game pays for its share
    std::map<std::string, std::map<int, double>> paid_runs(const std::map<std::string, GameUse> &games, double included);

    // Delete the days nobody can open any more
    void sweep(db::Database &database);

    // Add /api/costs and what the main asks the other servers
    void add_routes(http::Router &router);
} // namespace ansekai::usage::costs
