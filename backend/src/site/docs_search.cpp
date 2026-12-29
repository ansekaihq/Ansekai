#include "ansekai/site/docs_search.hpp"

#include "ansekai/core/text.hpp"
#include "ansekai/db/database.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <mutex>
#include <set>

/**
 * Usings
 */
using ansekai::db::Row;
using ansekai::db::Rows;
using ansekai::site::docs::Hit;
using ansekai::site::docs::Index;
using ansekai::site::docs::Page;
using ansekai::site::docs::Part;
using ansekai::site::docs::Passage;

/**
 * Constants
 */
constexpr std::size_t kMaxWordSize = 64;    // Longer runs of letters are keys and hashes, nobody looks for them
constexpr std::size_t kMaxJoined = 8;       // Words that one joined name may have, a path of a file has a few
constexpr std::size_t kMinBeginning = 3;    // Letters a word needs to stand for the longer ones it begins
constexpr std::size_t kMaxAsked = 32;       // Words of one question that count
constexpr std::size_t kMostOfPage = 3;      // Parts of one page in an answer, the others are left to other pages
constexpr std::size_t kPieceSize = 600;
constexpr std::size_t kPieceLead = 120;     // Bytes a piece may begin before the first word it is about

// What a word counts by where it stands. A text counts a word up to kRepeat + 1 however often it has it, long texts count each one less
constexpr double kHeadingWeight = 2.5;
constexpr double kTitleWeight = 2;
constexpr double kAboveWeight = 1.0;
constexpr double kGroupWeight = 0.3;
constexpr double kRepeat = 1.2;
constexpr double kLength = 0.6;
constexpr double kBeginningWeight = 0.5; // A word that only begins like the one asked for
constexpr double kPairWeight = 0.8;      // Two words behind each other, on top of what each of them counts
constexpr double kChatterWeight = 0.1;

// Words of a question that PostgreSQL doesn't take for empty, few pages have them and that would make them look like the point of it
constexpr std::array<std::string_view, 30> kChatter = {"able",  "anybody", "anyone",   "anything", "best", "could", "explain", "find",   "get",   "hello",
                                                       "help",  "hey",     "hi",       "know",     "like", "mean",  "need",    "please", "possible", "show",
                                                       "should", "something", "tell",  "thanks",   "thing", "try",  "understand", "want", "way",   "would"};

namespace
{
    enum class Kind
    {
        Plain,  // It has a stem
        Joined, // Code like ansekai.mail.send, found as it is written
        Tail    // The end of a joined one, like mail.send
    };

    struct Word
    {
        std::string text; // Small letters
        std::size_t start;
        Kind kind;
    };

    std::string lowered(std::string_view text)
    {
        std::string result(text);

        std::ranges::transform(result, result.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });

        return result;
    }

    // Bytes of the mark at this place, zero when a letter or a digit stands there. A letter of another language counts as one, the marks and spaces of
    // Unicode that people paste don't
    std::size_t mark_at(std::string_view text, std::size_t at)
    {
        auto letter = static_cast<unsigned char>(text[at]);
        auto next = static_cast<unsigned char>(at + 1 < text.size() ? text[at + 1] : 0);

        if (letter < 0x80)
        {
            return std::isalnum(letter) ? 0 : 1;
        }

        std::size_t size = letter == 0xC2 ? 2 : letter == 0xE2 && (next == 0x80 || next == 0x81) ? 3 : 0;

        return std::min(size, text.size() - at);
    }

    // Bytes that hold two words of one name together at this place, zero when a name ends here
    std::size_t joint_at(std::string_view text, std::size_t at)
    {
        std::size_t size = text.substr(at).starts_with("::") ? 2 : at < text.size() && std::string_view("._-:/").contains(text[at]) ? 1 : 0;

        return size > 0 && at + size < text.size() && mark_at(text, at + size) == 0 ? size : 0;
    }

    // Where the words of AnsekaiClient, playerId or HTTPServer begin
    std::vector<std::size_t> humps_of(std::string_view atom)
    {
        auto upper = [atom](std::size_t at) { return at < atom.size() && std::isupper(static_cast<unsigned char>(atom[at])); };
        auto lower = [atom](std::size_t at) { return at < atom.size() && std::islower(static_cast<unsigned char>(atom[at])); };
        std::vector<std::size_t> starts = {0};

        for (std::size_t at = 1; at < atom.size(); at++)
        {
            if (upper(at) && (!upper(at - 1) || lower(at + 1)))
            {
                starts.push_back(at);
            }
        }

        return starts;
    }

    // The words of a text. A name of code gives itself and every word in it, "isn't" gives none and "player's" only the player
    std::vector<Word> words_of(std::string_view text)
    {
        std::vector<Word> words;
        std::size_t at = 0;

        auto add = [&words, text](std::size_t start, std::size_t end, Kind kind)
        {
            if (end - start <= kMaxWordSize)
            {
                words.push_back({lowered(text.substr(start, end - start)), start, kind});
            }
        };

        while (at < text.size())
        {
            if (std::size_t mark = mark_at(text, at); mark > 0)
            {
                at += mark;
                continue;
            }

            std::vector<std::pair<std::size_t, std::size_t>> atoms;

            for (std::size_t joint = 0;; at += joint)
            {
                std::size_t start = at;

                while (at < text.size() && mark_at(text, at) == 0)
                {
                    at++;
                }

                atoms.emplace_back(start, at);
                joint = joint_at(text, at);

                if (joint == 0)
                {
                    break;
                }
            }

            // The short end behind an apostrophe is no word of its own
            std::size_t apostrophe = text.substr(at).starts_with('\'') ? 1 : text.substr(at).starts_with("\u2019") ? 3 : 0;
            std::size_t after = at + apostrophe;

            while (apostrophe > 0 && after < text.size() && std::isalpha(static_cast<unsigned char>(text[after])))
            {
                after++;
            }

            std::string_view ending = text.substr(at + apostrophe, after - at - apostrophe);
            bool negation = ending == "t" && text[at - 1] == 'n';

            if (ending.size() == 1 || ending == "re" || ending == "ve" || ending == "ll")
            {
                at = after;
            }

            if (negation && atoms.size() == 1)
            {
                continue;
            }

            for (std::size_t first = 0; first + 1 < std::min(atoms.size(), kMaxJoined); first++)
            {
                add(atoms[first].first, atoms.back().second, first == 0 ? Kind::Joined : Kind::Tail);
            }

            for (auto [start, end] : atoms)
            {
                auto humps = humps_of(text.substr(start, end - start));

                add(start, end, Kind::Plain);

                for (std::size_t hump = 0; humps.size() > 1 && hump < humps.size(); hump++)
                {
                    add(start + humps[hump], hump + 1 < humps.size() ? start + humps[hump + 1] : end, Kind::Plain);
                }
            }
        }

        return words;
    }

    // What a heading says without the marks of Markdown: the text of a link, code and bold text without what is around them
    std::string plain(std::string_view line)
    {
        std::string text;

        for (std::size_t at = 0; at < line.size(); at++)
        {
            if (line[at] == '`' || line[at] == '*')
            {
                continue;
            }

            if (std::size_t middle = line[at] == '[' ? line.find("](", at) : std::string_view::npos; middle != std::string_view::npos)
            {
                if (std::size_t end = line.find(')', middle); end != std::string_view::npos)
                {
                    text += plain(line.substr(at + 1, middle - at - 1));
                    at = end;
                    continue;
                }
            }

            text += line[at];
        }

        return text;
    }

    // The key of two words behind each other, no word has a space in it
    std::string pair_of(std::string_view first, std::string_view second)
    {
        return std::string(first) + " " + std::string(second);
    }

    std::string_view trimmed(std::string_view text)
    {
        constexpr std::string_view kSpaces = " \t\r\n";
        std::size_t start = text.find_first_not_of(kSpaces);

        return start == std::string_view::npos ? std::string_view() : text.substr(start, text.find_last_not_of(kSpaces) - start + 1);
    }

    // The id the docs site makes of a heading (idOf in its markdown.ts), without the number of one that comes again
    std::string anchor_of(std::string_view heading)
    {
        std::string anchor;

        for (char letter : lowered(heading))
        {
            if ((letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9'))
            {
                anchor += letter;
            }
            else if (!anchor.empty() && anchor.back() != '-')
            {
                anchor += '-';
            }
        }

        if (anchor.ends_with('-'))
        {
            anchor.pop_back();
        }

        return anchor.empty() ? "section" : anchor;
    }

    // A code block: what opened it and how many of them, a line with at least as many closes it
    struct Fence
    {
        char mark = 0;
        std::size_t size = 0;

        // Is this line inside a code block or one of its two ends
        bool holds(std::string_view line)
        {
            std::size_t indent = std::min(line.find_first_not_of(' '), line.size());
            std::string_view rest = line.substr(indent);
            char first = rest.empty() ? '\0' : rest.front();
            std::size_t run = std::min(rest.find_first_not_of(first), rest.size());

            if (indent > 3 || (first != '`' && first != '~') || run < 3)
            {
                return size > 0;
            }

            if (size > 0)
            {
                if (first == mark && run >= size && trimmed(rest.substr(run)).empty())
                {
                    size = 0;
                }

                return true;
            }

            // ```like this``` is code inside a line
            if (first == '`' && rest.substr(run).contains('`'))
            {
                return false;
            }

            mark = first;
            size = run;

            return true;
        }
    };

    // How many # a heading has, zero for any other line
    int level_of(std::string_view line)
    {
        std::size_t indent = std::min(line.find_first_not_of(' '), line.size());
        std::size_t end = std::min(line.find_first_not_of('#', indent), line.size());
        std::size_t level = end - indent;

        return indent <= 3 && level >= 1 && level <= 6 && (end == line.size() || line[end] == ' ' || line[end] == '\t' || line[end] == '\r') ? static_cast<int>(level) : 0;
    }

    std::string heading_of(std::string_view line)
    {
        std::string_view text = trimmed(line);

        text = trimmed(text.substr(std::min(text.find_first_not_of('#'), text.size())));

        // The # at the end of a line only close it when they stand apart
        if (std::size_t last = text.find_last_not_of('#'); last == std::string_view::npos)
        {
            text = {};
        }
        else if (last + 1 < text.size() && (text[last] == ' ' || text[last] == '\t'))
        {
            text = trimmed(text.substr(0, last));
        }

        return std::string(trimmed(plain(text)));
    }

    // PostgreSQL knows the stems of English and the words that say nothing, both come with every installation
    std::vector<std::string> stems_of(const std::vector<std::string> &words)
    {
        std::string all;
        std::vector<std::string> stems;

        for (const std::string &word : words)
        {
            all += (all.empty() ? "" : " ") + word;
        }

        for (const Row &row : ansekai::db::thread_connection().query("SELECT array_to_string(ts_lexize('pg_catalog.english_stem', word), '') "
                                                                     "FROM unnest(string_to_array($1, ' ')) WITH ORDINALITY AS asked (word, place) ORDER BY place",
                                                                     {all}))
        {
            stems.push_back(row[0].value_or(""));
        }

        stems.resize(words.size());

        return stems;
    }
} // namespace

/**
 * Split a page at its headings
 */
std::vector<Part> ansekai::site::docs::parts_of(const Page &page)
{
    std::string_view body = page.body;
    std::vector<Part> parts(1);
    std::unordered_map<std::string, int> taken; // Every heading gets an id on the docs site, a second one of the same name has a number behind it
    std::string above;
    Fence fence;
    bool first = true;

    for (std::size_t start = 0; start < body.size();)
    {
        std::size_t end = std::min(body.find('\n', start), body.size());
        std::string_view line = body.substr(start, end - start);
        std::size_t next = std::min(end + 1, body.size());
        int level = fence.holds(line) ? 0 : level_of(line);

        if (level > 0)
        {
            std::string heading = heading_of(line);

            // The docs site shows the title above the page and leaves out a first heading that says the same
            if (!first || level != 1 || lowered(heading) != lowered(trimmed(page.title)))
            {
                std::string anchor = anchor_of(heading);

                if (int count = taken[anchor]++; count > 0)
                {
                    anchor += "-" + std::to_string(count);
                }

                if (level == 2 || level == 3)
                {
                    above = level == 2 ? "" : above;
                    parts.back().end = start;
                    parts.push_back({heading, above, anchor, level, start, next, 0});
                    above = level == 2 ? heading : above;
                }
            }

            first = false;
        }

        start = next;
    }

    parts.back().end = body.size();

    return parts;
}

/**
 * A heading with everything below it
 */
std::optional<Passage> ansekai::site::docs::below(const Page &page, std::string_view heading)
{
    auto parts = parts_of(page);
    std::string wanted = lowered(heading_of(heading));
    auto part = std::ranges::find_if(parts, [&wanted](const Part &item) { return item.level > 0 && lowered(item.heading) == wanted; });

    if (part == parts.end())
    {
        part = std::ranges::find_if(parts, [&wanted](const Part &item) { return item.level > 0 && item.anchor == wanted; });
    }

    if (part == parts.end())
    {
        return std::nullopt;
    }

    auto last = std::find_if(part + 1, parts.end(), [part](const Part &item) { return item.level <= part->level; });

    return Passage{part->heading, part->anchor, page.body.substr(part->start, std::prev(last)->end - part->start)};
}

/**
 * Read the pages
 */
Index::Index(std::vector<Page> pages, Stems stems) : pages_(std::move(pages)), stems_(std::move(stems))
{
    // Every word once with its stem, so PostgreSQL is asked a single time
    struct Text
    {
        std::vector<Word> heading;
        std::vector<Word> above;
        std::vector<Word> text;
        double length = 0;
    };

    std::vector<std::vector<Word>> titles;
    std::vector<std::vector<Word>> groups;
    std::vector<Text> texts;
    std::set<std::string> plain_words;
    double length = 0;

    auto read = [&plain_words](std::string_view text)
    {
        auto words = words_of(text);

        for (const Word &word : words)
        {
            if (word.kind == Kind::Plain)
            {
                plain_words.insert(word.text);
            }
        }

        return words;
    };

    for (std::size_t page = 0; page < pages_.size(); page++)
    {
        // The words of the slug one by one, joined they would be a name nobody writes
        std::string slug = pages_[page].slug;

        std::ranges::replace(slug, '-', ' ');
        titles.push_back(read(pages_[page].title + " " + slug));
        groups.push_back(read(pages_[page].section));

        for (Part &part : parts_of(pages_[page]))
        {
            Text text;

            text.heading = part.level == 0 ? titles.back() : read(part.heading); // The start of a page is about its title
            text.above = read(part.above);
            text.text = read(std::string_view(pages_[page].body).substr(part.text, part.end - part.text));
            text.length = static_cast<double>(std::ranges::count(text.text, Kind::Plain, &Word::kind));
            length += text.length;
            texts.push_back(std::move(text));
            entries_.push_back({page, std::move(part), {}});
        }
    }

    std::vector<std::string> words(plain_words.begin(), plain_words.end());
    std::vector<std::string> stem_list = words.empty() ? std::vector<std::string>() : stems_(words);
    std::unordered_map<std::string_view, std::string_view> stem_of;

    for (std::size_t index = 0; index < words.size(); index++)
    {
        stem_of[words[index]] = stem_list[index];
    }

    auto term_of = [this](const std::string &key)
    {
        auto [found, added] = terms_.try_emplace(key, static_cast<uint32_t>(terms_.size()));

        if (added)
        {
            postings_.emplace_back();
        }

        return found->second;
    };

    // The terms of a text with the place of each. Two words behind each other are a term of their own: "tick rate" says more than a tick and a rate
    auto terms_of = [this, &stem_of, &term_of](const std::vector<Word> &words, std::vector<Place> &places, std::vector<uint32_t> &pairs)
    {
        std::string before;

        for (const Word &word : words)
        {
            std::string key(word.kind == Kind::Plain ? stem_of[word.text] : std::string_view(word.text));

            if (key.empty())
            {
                continue;
            }

            places.push_back({static_cast<uint32_t>(word.start), term_of(key)});
            forms_.emplace_back(word.text, places.back().term);

            if (word.kind == Kind::Plain)
            {
                if (!before.empty())
                {
                    pairs.push_back(term_of(pair_of(before, key)));
                }

                before = std::move(key);
            }
        }
    };

    double usual = entries_.empty() ? 1 : std::max(1.0, length / static_cast<double>(entries_.size()));

    for (std::size_t index = 0; index < entries_.size(); index++)
    {
        Entry &entry = entries_[index];
        std::map<uint32_t, double> weights;
        std::map<uint32_t, int> counts;
        std::vector<uint32_t> pairs;

        // Each of these counts a word once, a title that says it twice is no better
        for (auto [words, weight] : {std::pair(&titles[entry.page], kTitleWeight), std::pair(&groups[entry.page], kGroupWeight), std::pair(&texts[index].heading, kHeadingWeight),
                                     std::pair(&texts[index].above, kAboveWeight)})
        {
            std::vector<Place> places;
            std::vector<uint32_t> named;

            terms_of(*words, places, named);

            for (const Place &place : places)
            {
                named.push_back(place.term);
            }

            for (uint32_t term : std::set(named.begin(), named.end()))
            {
                weights[term] += weight;
            }
        }

        terms_of(texts[index].text, entry.places, pairs);

        for (const Place &place : entry.places)
        {
            counts[place.term]++;
        }

        for (uint32_t pair : pairs)
        {
            counts[pair]++;
        }

        double repeat = kRepeat * (1 - kLength + kLength * texts[index].length / usual);

        for (auto [term, count] : counts)
        {
            weights[term] += count * (kRepeat + 1) / (count + repeat);
        }

        for (auto [term, weight] : weights)
        {
            postings_[term].push_back({static_cast<uint32_t>(index), static_cast<float>(weight)});
        }
    }

    std::ranges::sort(forms_);
    forms_.erase(std::ranges::unique(forms_).begin(), forms_.end());
}

/**
 * The words of a question and what each of them stands for
 */
std::vector<Index::Terms> Index::asked(std::string_view question) const
{
    std::vector<Word> words;
    std::set<std::string> seen;
    std::vector<std::string> texts;

    for (Word &word : words_of(question))
    {
        if (word.kind != Kind::Tail && words.size() < kMaxAsked && seen.insert(word.text).second)
        {
            words.push_back(std::move(word));
            texts.push_back(words.back().text);
        }
    }

    // The rarer a word is, the more it says
    auto worth = [this](std::size_t parts) { return std::log(1 + (static_cast<double>(entries_.size() - parts) + 0.5) / (static_cast<double>(parts) + 0.5)); };
    std::vector<std::string> stems = texts.empty() ? std::vector<std::string>() : stems_(texts);
    std::vector<Terms> result;
    std::set<std::string> taken;

    for (std::size_t index = 0; index < words.size(); index++)
    {
        const Word &word = words[index];
        const std::string &key = word.kind == Kind::Plain ? stems[index] : word.text;

        // "room" and "rooms" in one question are one word
        if (key.empty() || !taken.insert(key).second)
        {
            continue;
        }

        double weight = std::ranges::find(kChatter, word.text) != kChatter.end() ? kChatterWeight : 1;
        auto exact = terms_.find(key);
        Terms terms;

        if (exact != terms_.end())
        {
            terms[exact->second] = static_cast<float>(weight * worth(postings_[exact->second].size()));
        }

        // The words that begin with it count together, or one rare name that begins with "room" would be worth more than all the rooms
        if (word.text.size() >= kMinBeginning)
        {
            std::set<uint32_t> longer;
            std::set<uint32_t> parts;

            for (auto form = std::ranges::lower_bound(forms_, word.text, {}, &std::pair<std::string, uint32_t>::first); form != forms_.end() && form->first.starts_with(word.text); form++)
            {
                longer.insert(form->second);
            }

            for (uint32_t term : longer)
            {
                for (const Posting &posting : postings_[term])
                {
                    parts.insert(posting.entry);
                }
            }

            for (uint32_t term : longer)
            {
                terms.try_emplace(term, static_cast<float>(weight * kBeginningWeight * worth(parts.size())));
            }
        }

        if (!terms.empty())
        {
            result.push_back(std::move(terms));
        }
    }

    // The words that stand behind each other in the question, a text that has them like that is about the same thing
    std::string before;

    for (std::size_t index = 0; index < words.size(); index++)
    {
        if (words[index].kind != Kind::Plain || stems[index].empty())
        {
            continue;
        }

        if (auto pair = before.empty() ? terms_.end() : terms_.find(pair_of(before, stems[index])); pair != terms_.end())
        {
            result.push_back({{pair->second, static_cast<float>(kPairWeight * worth(postings_[pair->second].size()))}});
        }

        before = stems[index];
    }

    return result;
}

/**
 * The piece of a text that has the most of the words, from the beginning of a line where one is near
 */
std::string Index::piece_of(const Entry &entry, const Terms &terms) const
{
    std::string_view text = std::string_view(pages_[entry.page].body).substr(entry.part.text, entry.part.end - entry.part.text);
    std::size_t start = 0;
    float best = 0;

    for (std::size_t first = 0; first < entry.places.size(); first++)
    {
        std::set<uint32_t> seen;
        float sum = 0;

        if (!terms.contains(entry.places[first].term))
        {
            continue;
        }

        for (std::size_t place = first; place < entry.places.size() && entry.places[place].offset < entry.places[first].offset + kPieceSize - kPieceLead; place++)
        {
            auto term = terms.find(entry.places[place].term);

            if (term != terms.end() && seen.insert(term->first).second)
            {
                sum += term->second;
            }
        }

        if (sum > best)
        {
            best = sum;
            start = entry.places[first].offset;
        }
    }

    // A few words before it belong to it: from the beginning of a line, or of a word when the line is long
    std::size_t from = start > kPieceLead ? start - kPieceLead : 0;

    if (from > 0)
    {
        std::string_view lead = text.substr(from, start - from);
        std::size_t line = lead.find('\n');
        std::size_t space = lead.find(' ');

        from = line != std::string_view::npos ? from + line + 1 : space != std::string_view::npos ? from + space + 1 : start;
    }

    std::string piece = ansekai::core::start_of(text.substr(from), kPieceSize);

    // The last word is a whole one, unless there is only one
    if (from + piece.size() < text.size())
    {
        if (std::size_t space = piece.find_last_of(" \n"); space != std::string::npos && space > kPieceSize / 2)
        {
            piece.resize(space);
        }
    }

    return std::string(trimmed(piece));
}

/**
 * The parts that answer a question
 */
std::vector<Hit> Index::search(std::string_view question, std::size_t most) const
{
    std::vector<float> scores(entries_.size());
    Terms terms;

    for (const Terms &word : asked(question))
    {
        std::vector<float> best(entries_.size());

        for (auto [term, value] : word)
        {
            terms[term] = std::max(terms[term], value);

            for (const Posting &posting : postings_[term])
            {
                best[posting.entry] = std::max(best[posting.entry], value * posting.weight);
            }
        }

        for (std::size_t index = 0; index < scores.size(); index++)
        {
            scores[index] += best[index];
        }
    }

    std::vector<std::size_t> order;

    for (std::size_t index = 0; index < scores.size(); index++)
    {
        if (scores[index] > 0)
        {
            order.push_back(index);
        }
    }

    // Two that say as much stay in the order of the docs
    std::ranges::stable_sort(order, [&scores](std::size_t first, std::size_t second) { return scores[first] > scores[second]; });

    std::vector<Hit> hits;
    std::map<std::size_t, std::size_t> of_page;

    for (std::size_t index : order)
    {
        const Entry &entry = entries_[index];

        if (hits.size() == most)
        {
            break;
        }

        if (of_page[entry.page]++ < kMostOfPage)
        {
            hits.push_back({&pages_[entry.page], &entry.part, piece_of(entry, terms)});
        }
    }

    return hits;
}

/**
 * The page with this slug
 */
const Page *Index::find(std::string_view slug) const
{
    auto page = std::ranges::find(pages_, slug, &Page::slug);

    return page == pages_.end() ? nullptr : &*page;
}

/**
 * Every page
 */
const std::vector<Page> &Index::pages() const
{
    return pages_;
}

/**
 * The index of the published pages
 */
std::shared_ptr<const Index> ansekai::site::docs::current()
{
    struct Made
    {
        std::shared_ptr<const Index> index;
        std::string version;
    };

    static std::mutex reading;
    static std::mutex making;
    static Made made;

    auto latest = []
    {
        std::scoped_lock lock(reading);

        return made;
    };

    // PostgreSQL gives a row another xmin with every write, whoever wrote it: the panel, a migration or a person with psql
    auto version_of = [](const Rows &rows)
    {
        std::string version;

        for (const Row &row : rows)
        {
            version += *row[0] + ":" + *row[1] + " ";
        }

        return version;
    };

    auto &database = ansekai::db::thread_connection();
    Made known = latest();

    if (known.index && known.version == version_of(database.query("SELECT id, xmin::text FROM docs WHERE published ORDER BY position, title, id")))
    {
        return known.index;
    }

    // One after the other: the first one makes it, whoever waited here finds it made
    std::scoped_lock turn(making);
    Rows rows = database.query("SELECT id, xmin::text, slug, title, section, body FROM docs WHERE published ORDER BY position, title, id");
    std::string version = version_of(rows);

    known = latest();

    if (known.index && known.version == version)
    {
        return known.index;
    }

    std::vector<Page> pages;

    for (const Row &row : rows)
    {
        pages.push_back({*row[2], *row[3], *row[4], *row[5]});
    }

    auto index = std::make_shared<const Index>(std::move(pages), stems_of);

    std::scoped_lock lock(reading);

    made = {index, version};

    return index;
}
