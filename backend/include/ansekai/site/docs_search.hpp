#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// The search over the docs for AI assistants: it finds the section that answers a question, not only its page
// The docs are a few hundred kilobytes, so their index lives in memory. PostgreSQL knows the stems of English words, it is asked only for those
namespace ansekai::site::docs
{
    struct Page
    {
        std::string slug;
        std::string title;
        std::string section; // Its group in the menu, like "Server code"
        std::string body;    // Markdown
    };

    // What stands below one ## or ### heading up to the next one. The first part of a page is what comes before all of them, it has no heading
    struct Part
    {
        std::string heading;
        std::string above;       // The ## heading a ### one stands under
        std::string anchor;      // The id the docs site gives the heading
        int level = 0;           // 2 or 3, 0 for the start of the page
        std::size_t start = 0;   // Where its heading begins in the body
        std::size_t text = 0;    // Where the text below the heading begins
        std::size_t end = 0;
    };

    // Split a page at its headings, a line of a code block is never one
    std::vector<Part> parts_of(const Page &page);

    // One heading with everything below it
    struct Passage
    {
        std::string heading;
        std::string anchor;
        std::string body;
    };

    // The passage of a heading, a ## one brings its ### ones along. The anchor of the heading names it too, empty when the page has none like it
    std::optional<Passage> below(const Page &page, std::string_view heading);

    // The stems of words in small letters, one for each and in their order, an empty one for a word that says nothing like "how"
    using Stems = std::function<std::vector<std::string>(const std::vector<std::string> &words)>;

    struct Hit
    {
        const Page *page;
        const Part *part;
        std::string piece; // Where the text says the most about the question
    };

    // The pages and every word of them, made once and only read after it, so all threads may search it
    class Index
    {
    public:
        // Read the pages, the stems are asked again for the words of every search
        Index(std::vector<Page> pages, Stems stems);

        Index(const Index &) = delete;
        Index &operator=(const Index &) = delete;

        // The parts that answer a question, the best one first and at most a few of one page. They point into the index
        std::vector<Hit> search(std::string_view question, std::size_t most) const;

        // The page with this slug, null when there is none
        const Page *find(std::string_view slug) const;

        // Every page in the order of the docs
        const std::vector<Page> &pages() const;

    private:
        // A word where it stands in the text of a part
        struct Place
        {
            uint32_t offset;
            uint32_t term;
        };

        struct Entry
        {
            std::size_t page;
            Part part;
            std::vector<Place> places;
        };

        // How much a part says about a term, from its title, its headings and its text together
        struct Posting
        {
            uint32_t entry;
            float weight;
        };

        using Terms = std::map<uint32_t, float>; // What each term counts

        std::vector<Terms> asked(std::string_view question) const; // The terms each word of a question stands for
        std::string piece_of(const Entry &entry, const Terms &terms) const;

        std::vector<Page> pages_;
        Stems stems_;
        std::vector<Entry> entries_;
        std::unordered_map<std::string, uint32_t> terms_;     // The stem of a word, or joined code like ansekai.mail.send as it is
        std::vector<std::vector<Posting>> postings_;          // By term
        std::vector<std::pair<std::string, uint32_t>> forms_; // Every word as it is written and its term, in order: the beginning of a word finds it here
    };

    // The index of the published pages, made again when one of them changed. It asks the database, so it never runs on a network thread
    std::shared_ptr<const Index> current();
} // namespace ansekai::site::docs
