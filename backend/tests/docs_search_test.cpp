#include "ansekai/site/docs_search.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using ansekai::site::docs::Index;
using ansekai::site::docs::Page;

// Stop the test if the condition is false, it also works in release builds
#define ANSEKAI_CHECK(condition)                                                                \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

namespace
{
    // Enough English for these pages, the real stems come from PostgreSQL and the e2e test has them
    std::vector<std::string> stems(const std::vector<std::string> &words)
    {
        constexpr std::array<std::string_view, 9> kEmpty = {"how", "do", "i", "my", "the", "a", "is", "why", "of"};
        std::vector<std::string> result;

        for (std::string word : words)
        {
            if (word.size() > 5 && word.ends_with("ing"))
            {
                word.resize(word.size() - 3);
            }
            else if (word.size() > 3 && word.ends_with('s'))
            {
                word.pop_back();
            }

            if (word.size() > 3 && word.ends_with('e'))
            {
                word.pop_back();
            }

            result.push_back(std::ranges::find(kEmpty, word) != kEmpty.end() ? "" : word);
        }

        return result;
    }

    // Where the first answers lead, like rooms#ending
    std::vector<std::string> found(const Index &index, std::string_view question)
    {
        std::vector<std::string> places;

        for (const auto &hit : index.search(question, 8))
        {
            places.push_back(hit.page->slug + "#" + hit.part->anchor);
        }

        return places;
    }

    bool first(const Index &index, std::string_view question, std::string_view place)
    {
        auto places = found(index, question);

        return !places.empty() && places.front() == place;
    }

    // A page is split where the docs site shows a heading, and the anchors are the ones it makes
    void pages_in_parts()
    {
        Page page{"guide", "Guide", "Start",
                  "# Guide\n\nHello.\n\n## Save a value\n\n```sh\n# no heading\n## none either\n```\n\n### In `Luau`\n\nText.\n\n#### Deeper\n\n"
                  "~~~~\n~~~\n## still code\n~~~~\n## Save a value ##\r\n\n    ## code by its spaces\n\n##no heading\n\n### [A link](/there) & more\nend"};
        auto parts = ansekai::site::docs::parts_of(page);

        ANSEKAI_CHECK(parts.size() == 5);
        ANSEKAI_CHECK(parts[0].level == 0 && parts[0].heading.empty() && parts[0].anchor.empty() && parts[0].start == 0);
        ANSEKAI_CHECK(parts[1].level == 2 && parts[1].heading == "Save a value" && parts[1].anchor == "save-a-value" && parts[1].above.empty());
        ANSEKAI_CHECK(parts[2].level == 3 && parts[2].heading == "In Luau" && parts[2].anchor == "in-luau" && parts[2].above == "Save a value");
        ANSEKAI_CHECK(parts[3].level == 2 && parts[3].heading == "Save a value" && parts[3].anchor == "save-a-value-1");
        ANSEKAI_CHECK(parts[4].heading == "A link & more" && parts[4].anchor == "a-link-more" && parts[4].end == page.body.size());

        for (std::size_t index = 1; index < parts.size(); index++)
        {
            ANSEKAI_CHECK(parts[index - 1].end == parts[index].start && parts[index].text > parts[index].start && page.body[parts[index].start] == '#');
        }

        // A first heading that isn't the title takes its anchor like any other
        ANSEKAI_CHECK(ansekai::site::docs::parts_of({"x", "Web SDK", "", "# Install\n## Install\n"}).back().anchor == "install-1");
        ANSEKAI_CHECK(ansekai::site::docs::parts_of({"x", "Install", "", "# Install\n## Install\n"}).back().anchor == "install");
        ANSEKAI_CHECK(ansekai::site::docs::parts_of({"x", "Empty", "", ""}).size() == 1);

        // A code block nobody closes goes on to the end
        ANSEKAI_CHECK(ansekai::site::docs::parts_of({"x", "X", "", "## One\n```\n## Two\n"}).size() == 2);
    }

    // A heading brings what stands below it, by its words or its anchor
    void one_heading()
    {
        Page page{"guide", "Guide", "Start", "# Guide\n\n## First\n\none\n\n### Inner\n\ntwo\n\n## Second\n\nthree\n"};

        ANSEKAI_CHECK(ansekai::site::docs::below(page, "first")->body == "## First\n\none\n\n### Inner\n\ntwo\n\n");
        ANSEKAI_CHECK(ansekai::site::docs::below(page, "### Inner")->body == "### Inner\n\ntwo\n\n");
        ANSEKAI_CHECK(ansekai::site::docs::below(page, "SECOND")->body == "## Second\n\nthree\n");
        ANSEKAI_CHECK(ansekai::site::docs::below(page, "second")->anchor == "second");
        ANSEKAI_CHECK(!ansekai::site::docs::below(page, "Third") && !ansekai::site::docs::below(page, "") && !ansekai::site::docs::below(page, "Guide"));
    }

    const std::vector<Page> kPages = {
        {"player-data", "Player Data", "Modules", "# Player Data\n\nEvery player keeps values.\n\n## Versions\n\nTwo devices save the same key, the older one is told.\n"},
        {"rooms", "Rooms", "Server code",
         "# Rooms\n\nA match with players.\n\n## Templates\n\nThe tick rate goes up to 128 and `maxPlayers` is a limit.\n\n## Ending\n\nA room closes when it is empty.\n\n"
         "## Finding one\n\nMatchmaking puts players in a room.\n"},
        {"limits", "Rate limits", "Security", "# Rate limits\n\nA client that asks too often waits.\n"},
        {"mail", "Mail", "Modules",
         "# Mail\n\nLetters to players.\n\n## From Luau\n\n```luau\nansekai.mail.send(player, { template = \"gift\" })\n```\n\n## Pictures\n\nA picture isn't larger than 2 MB.\n"},
        {"unity", "Unity SDK", "SDKs", "# Unity SDK\n\n## Start\n\n`var client = new AnsekaiClient(options);` and `client.Rooms.JoinRoom(id)`.\n"},
    };

    void questions()
    {
        Index index(kPages, stems);

        ANSEKAI_CHECK(first(index, "room", "rooms#") && first(index, "ROOMS?", "rooms#"));
        ANSEKAI_CHECK(first(index, "how do I save the data of my player", "player-data#versions") || first(index, "how do I save the data of my player", "player-data#"));
        ANSEKAI_CHECK(first(index, "saving", "player-data#versions"));
        ANSEKAI_CHECK(first(index, "Why is my room closing?", "rooms#ending"));
        ANSEKAI_CHECK(first(index, "how many ticks go up to 128 in a room", "rooms#templates"));

        // The beginning of a word is enough from three letters on
        ANSEKAI_CHECK(first(index, "matchm", "rooms#finding-one") && found(index, "tw").empty());

        // Code by its whole name, by a part of it and by its words
        for (const char *name : {"ansekai.mail.send", "mail.send", "ansekai.mail", "ansekai.mail.send()", "AnsekaiMail send"})
        {
            ANSEKAI_CHECK(first(index, name, "mail#from-luau"));
        }

        ANSEKAI_CHECK(first(index, "AnsekaiClient", "unity#start") && first(index, "ansekaiclient", "unity#start") && first(index, "join", "unity#start"));
        ANSEKAI_CHECK(first(index, "maxPlayers", "rooms#templates"));

        // Words that say nothing find nothing, and "isn't" is one of them
        ANSEKAI_CHECK(found(index, "how do I").empty() && found(index, "isn't").empty() && found(index, "isn\u2019t").empty() && found(index, "").empty() && found(index, "?!").empty());
        ANSEKAI_CHECK(found(index, "zzqx").empty());

        // A word nobody has takes nothing away from the others
        ANSEKAI_CHECK(first(index, "zzqx templates", "rooms#templates"));
        ANSEKAI_CHECK(index.find("mail")->title == "Mail" && !index.find("nothing") && index.pages().size() == kPages.size());
        ANSEKAI_CHECK(Index({}, stems).search("room", 8).empty());
    }

    // One page never fills the answer, and the answer has a size
    void many_parts()
    {
        std::vector<Page> pages;

        for (int page = 0; page < 5; page++)
        {
            Page made{"page-" + std::to_string(page), "Page", "Test", ""};

            for (int part = 0; part < 6; part++)
            {
                made.body += "## Heading " + std::to_string(part) + "\n\nA dragon.\n";
            }

            pages.push_back(made);
        }

        Index index(pages, stems);
        auto places = found(index, "dragon");

        ANSEKAI_CHECK(places.size() == 8 && places[2].starts_with("page-0#") && places[3].starts_with("page-1#"));
        ANSEKAI_CHECK(index.search("dragon", 2).size() == 2);
    }

    // The piece is around the words, and it begins and ends with whole letters
    void pieces()
    {
        std::string far;

        for (int line = 0; line < 200; line++)
        {
            far += "Nothing to see in line " + std::to_string(line) + ".\n";
        }

        Index index({{"far", "Far", "Test", far + "Here the dragon sleeps.\n" + far}}, stems);
        std::string piece = index.search("dragon", 1).front().piece;

        ANSEKAI_CHECK(piece.contains("the dragon sleeps") && piece.starts_with("Nothing") && piece.size() <= 600);

        for (std::size_t shift = 0; shift < 3; shift++)
        {
            std::string letters = std::string(shift, 'x');

            for (int letter = 0; letter < 400; letter++)
            {
                letters += "\u015f\u20ac";
            }

            Index long_words({{"long", "Long", "Test", letters + " dragon " + letters}}, stems);
            piece = long_words.search("dragon", 1).front().piece;

            ANSEKAI_CHECK(piece.starts_with("dragon ") && piece.size() <= 600);
            ANSEKAI_CHECK(piece.ends_with("\u015f") || piece.ends_with("\u20ac") || piece.ends_with("x"));
        }
    }
} // namespace

int main()
{
    pages_in_parts();
    one_heading();
    questions();
    many_parts();
    pieces();

    std::puts("docs search tests passed");
}
