#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/game_mail/template.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

// The mail templates of a game and their pictures in the database
namespace ansekai::game_mail
{
    struct Stored
    {
        std::string id;
        std::string name;
        int version = 0;
        Template content;
    };

    // What the list of the panel shows of one, without its content
    struct Listed
    {
        std::string id;
        std::string name;
        int version = 0;
        std::string updated_at;
        std::string subject;
        std::string accent;
        std::string parameters; // Their names with commas
        int64_t opted_out = 0;  // Players who want none of it
    };

    std::vector<Listed> templates(db::Database &database, const std::string &game_id);
    std::optional<Stored> template_by_id(db::Database &database, const std::string &game_id, const std::string &id);

    // The template code names, as it is now
    std::optional<Stored> template_by_name(db::Database &database, const std::string &game_id, const std::string &name);

    // A version of a template a mail was written with, nothing when it is gone
    std::optional<Template> template_version(db::Database &database, const std::string &template_id, int version);

    // Save a template under its name, a new version when it is there. An empty id makes one and gets its id. Empty is done, any other text the word for what is wrong
    std::string save_template(db::Database &database, const std::string &game_id, std::string &id, const std::string &name, const Template &content);

    bool delete_template(db::Database &database, const std::string &game_id, const std::string &id);

    // Keep a picture, its id or the word for what is wrong in the second text
    std::string add_image(db::Database &database, const std::string &game_id, std::string_view data, std::string &wrong);

    // The bytes of pictures of a game, by their ids
    std::map<std::string, std::string> images(db::Database &database, const std::string &game_id, const std::vector<std::string> &ids);

    struct Look
    {
        std::string accent = "#5b4bff";
        std::string logo; // The id of a picture, or empty
    };

    // How the mails with codes of a game look
    Look look(db::Database &database, const std::string &game_id);
    std::string save_look(db::Database &database, const std::string &game_id, const Look &look);

    // Versions nobody sees and no mail waits for, and pictures no template has
    void clean_templates(db::Database &database);
} // namespace ansekai::game_mail
