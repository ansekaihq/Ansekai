#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <string_view>

// Addresses of ours for the mails of games, like name@ansekai.games. Here is what the home of a game knows of them: the row beside its own accounts, what its
// developer may send, and how a mail is handed to the main. What the main does with it is in post.hpp
namespace ansekai::game_mail
{
    // What decides how much a developer sends in a day with addresses of ours
    struct Standing
    {
        std::string plan;
        int approved = 0;        // A number the admin approved, 0 is none
        std::string approved_on; // The plan the account had then, a smaller one ends the number
        std::string stopped;     // texts, all or empty
    };

    // Mails a day over all games of the developer, 0 sends only tests
    int mail_day(const Standing &standing);

    // How much of the day mails of code may take, the rest is kept for codes
    int texts_a_day(int day);

    // Would people take the part before the @ for somebody it isn't: us, a role like support, or a brand. Signs that look alike count as the same
    bool closed_name(std::string_view text);

    // The same for the name a mail shows. Roles are fine there beside another word, "Moonfall Support" is a good sender
    bool closed_sender(std::string_view text);

    // Is this an address of our domain or below it. Only the main can tell
    bool below_ours(std::string_view address);

    // The part before the @: 3 to 32 small letters, digits and dashes inside
    bool valid_ready_name(std::string_view name);

    // The columns of a Standing with the users as u, in the order standing_from reads them
    inline constexpr const char *kStandingColumns = "u.plan, COALESCE(u.mail_day_limit, 0), COALESCE(u.mail_day_plan, ''), COALESCE(u.mail_stopped, '')";

    Standing standing_from(const db::Row &row, std::size_t first);

    // The account that sends for a game when nobody names one: its main one. An address of ours that may only send tests, or rests, gives the job to an own account
    // that works
    struct Sending
    {
        std::string id;
        std::string address;
        bool ready = false;
    };

    std::optional<Sending> sending_account(db::Database &database, const std::string &game_id);

    // What the developer typed for an address of ours
    struct ReadyForm
    {
        std::string name; // Counts only until the first mail went out
        std::string sender_name;
        std::string reply_to; // The own address or the one of a tester, empty is none
    };

    // Take a name for the game and save the address beside its accounts. An empty text is done, any other the word for what is wrong
    std::string save_ready(db::Database &database, const std::string &game_id, const ReadyForm &form);

    // Something about a developer changed that mails may have waited for: they are asked about again now and not in an hour
    void try_again(db::Database &database, const std::string &user_id);

    // What the main said about a mail
    struct Handed
    {
        std::string result; // sent, refused, later or unsure
        std::string why;    // A word for the page of the developer
        int seconds = 0;    // Until it may be asked again
        std::string what = "mail"; // For whom later counts: this mail, the texts of the developer or all mails of the address
    };

    nlohmann::json handed_json(const Handed &handed);

    // Hand a mail to the main: on the main itself by a function call, on a node over the network. Takes no connection of the database on a node
    // The main is the name of it as the database knows it, empty on the main
    Handed hand_over(const std::string &main, const nlohmann::json &mail);

    // The name of the main of this network, empty on the main itself
    std::string main_of(db::Database &database);
} // namespace ansekai::game_mail
