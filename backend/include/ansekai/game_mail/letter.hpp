#pragma once

#include <string>
#include <utility>
#include <vector>

namespace ansekai::game_mail
{
    // Everything one mail is made of. The addresses are strict ones, the texts went through the forms
    struct Letter
    {
        std::string from;
        std::string sender_name;
        std::string to;
        std::string subject;
        std::string text;
        std::string html;                                           // The same to look at, empty is a mail of text alone. Only template.cpp writes it
        std::vector<std::pair<std::string, std::string>> pictures; // The name after "cid:" and the PNG
        std::string token;                                         // Random letters and digits, the same in every try
        std::vector<std::pair<std::string, std::string>> headers; // Of this server only, never of a customer
    };

    // The whole mail as it goes to the server. Throws when a part isn't in its strict form, no mail goes out then
    std::string write_letter(const Letter &letter);

    // The mail with a code of a player: reset, verify, change for the new address and move for the one it leaves. The words are of this server, whoever has
    // the game: people learn to trust them, and a game can't ask for anything else here. It picks a color and a logo, the bytes of a PNG
    Letter code_letter(const std::string &type, const std::string &from, const std::string &sender_name, const std::string &to, const std::string &game, const std::string &code, bool tr,
                       const std::string &accent = "", const std::string &logo = "");

    // The mail that shows an owner that an account works
    Letter test_letter(const std::string &from, const std::string &sender_name, const std::string &to, const std::string &game, bool tr);
} // namespace ansekai::game_mail
