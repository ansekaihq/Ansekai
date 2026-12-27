#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/http/router.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace ansekai::site::hero
{
    // The kind of a video or a picture by its first bytes, what the sender claims counts for nothing. Empty for anything a page shouldn't show
    std::optional<std::string> video_type(std::string_view bytes);
    std::optional<std::string> picture_type(std::string_view bytes);

    // Read what the admin saves, only fields that are known stay. Empty means that the word says what is wrong
    std::optional<nlohmann::json> read(const nlohmann::json &body, std::string &wrong);

    // Read the scenes from the database, it runs at start and after every change
    void load(db::Database &database);

    // What a visitor gets: the order and the scenes that are shown, an empty object while the admin changed nothing
    nlohmann::json shown();

    // Add the routes: the files of the scenes for everybody, and the scenes and new files on the admin side
    void add_routes(http::Router &router);
} // namespace ansekai::site::hero
