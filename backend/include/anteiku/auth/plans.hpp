#pragma once

#include <optional>
#include <string_view>

namespace anteiku::auth
{
    struct Plan
    {
        std::string_view id;
        std::optional<int> game_limit; // Empty means no limit
    };

    // Get a plan by its id, empty means that there is no such plan
    std::optional<Plan> find_plan(std::string_view id);
} // namespace anteiku::auth
