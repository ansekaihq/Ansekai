#include "ansekai/game_mail/filling.hpp"
#include "ansekai/game_mail/pixels.hpp"
#include "ansekai/game_mail/qr.hpp"
#include "ansekai/game_mail/template.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>

/**
 * Usings
 */
using ansekai::game_mail::Part;
using ansekai::game_mail::Pixels;
using ansekai::game_mail::Template;

/**
 * Constants
 */
constexpr std::size_t kMaxKept = 16 * 1000 * 1000; // Bytes of pictures that were made and are needed again by the next mail

namespace
{
    // The same template goes to thousands of players: what is the same in all of their mails is made once. A picture never changes behind its id, so nothing
    // in here gets old
    class Kept
    {
    public:
        std::string get(const std::string &key, const std::function<std::string()> &make)
        {
            {
                std::scoped_lock lock(mutex_);

                if (auto found = made_.find(key); found != made_.end())
                {
                    found->second.used = ++clock_;
                    return found->second.data;
                }
            }

            std::string data = make();
            std::scoped_lock lock(mutex_);

            if (auto [place, added] = made_.try_emplace(key, One{data, ++clock_}); added)
            {
                size_ += key.size() + data.size();
            }

            while (size_ > kMaxKept)
            {
                auto oldest = std::ranges::min_element(made_, {}, [](const auto &one) { return one.second.used; });

                size_ -= oldest->first.size() + oldest->second.data.size();
                made_.erase(oldest);
            }

            return data;
        }

    private:
        struct One
        {
            std::string data;
            uint64_t used;
        };

        std::mutex mutex_;
        std::map<std::string, One> made_;
        std::size_t size_ = 0;
        uint64_t clock_ = 0;
    };

    Kept &kept()
    {
        static Kept all;

        return all;
    }

    int width_of(const Part &part, int place)
    {
        return std::max(1, place * part.width / 100);
    }

    // The middle of a picture, as large as it is: a smaller one of a drawing with few colors gets thousands of them and is the larger file in the end. One that
    // can't be taken apart here goes out as it is, no template with one is saved
    std::string cut(const Part &part, int place, const std::string &png)
    {
        return kept().get(ansekai::game_mail::picture_name(part, place, 0), [&]
        {
            auto pixels = ansekai::game_mail::read_png(png);

            return pixels ? ansekai::game_mail::write_png(ansekai::game_mail::cut_to(*pixels, static_cast<double>(width_of(part, place)) / part.height)) : png;
        });
    }

    // The logo in the size it has in a code. The code itself may be another one for each player, this is the slow half of it
    std::optional<Pixels> logo_of(const Part &part, const std::map<std::string, std::string> &images, int side)
    {
        auto image = images.find(part.image);

        if (image == images.end())
        {
            return std::nullopt;
        }

        std::string small = kept().get(std::format("{} in {}", part.image, side), [&]
        {
            auto pixels = ansekai::game_mail::read_png(image->second);

            return pixels ? ansekai::game_mail::write_png(ansekai::game_mail::fit_into(*pixels, side, side)) : "";
        });

        return ansekai::game_mail::read_png(small);
    }

    std::string qr(const Part &part, int place, const std::string &text, const std::map<std::string, std::string> &images)
    {
        auto modules = ansekai::game_mail::qr_modules(text, !part.image.empty());

        if (!modules)
        {
            return "";
        }

        int scale = ansekai::game_mail::qr_scale(*modules, width_of(part, place));
        auto logo = part.image.empty() ? std::nullopt : logo_of(part, images, ansekai::game_mail::qr_logo_side(*modules, scale));

        return ansekai::game_mail::write_png(ansekai::game_mail::draw_qr(*modules, {.dots = part.dots, .eyes = part.eyes, .ink = part.ink, .accent = part.accent, .fill = part.fill}, logo ? &*logo : nullptr, scale));
    }

    // Every picture a mail carries from the top down, with the text of a QR code
    template <typename Each> void each_picture(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &images, Each each)
    {
        int number = 0;

        for (const auto &beside : content.rows)
        {
            int place = ansekai::game_mail::place_of(beside.size());

            for (const Part &part : beside)
            {
                if (part.type == Part::Type::Qr)
                {
                    if (auto text = ansekai::game_mail::filled_qr(part.url, content.parameters, values))
                    {
                        each(ansekai::game_mail::picture_name(part, place, number), part, place, *text);
                    }

                    number++;
                }
                else if (part.type == Part::Type::Image && images.contains(part.image))
                {
                    each(ansekai::game_mail::picture_name(part, place, 0), part, place, std::string());
                }
            }
        }
    }
} // namespace

/**
 * The name of a picture in a mail
 */
std::string ansekai::game_mail::picture_name(const Part &part, int place, int number)
{
    return part.type == Part::Type::Qr ? std::format("qr-{}", number) : part.height == 0 ? part.image : std::format("{}-{}x{}", part.image, width_of(part, place), part.height);
}

/**
 * Does a mail need drawing
 */
bool ansekai::game_mail::needs_drawing(const Template &content)
{
    return std::ranges::any_of(content.rows | std::views::join, [](const Part &part) { return part.type == Part::Type::Qr || (part.type == Part::Type::Image && part.height > 0 && !part.image.empty()); });
}

/**
 * The names of the pictures of a mail
 */
std::vector<std::string> ansekai::game_mail::names_of_pictures(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &images)
{
    std::vector<std::string> names;

    each_picture(content, values, images, [&names](const std::string &name, const Part &, int, const std::string &)
    {
        if (!std::ranges::contains(names, name))
        {
            names.push_back(name);
        }
    });

    return names;
}

/**
 * The pictures of a mail
 */
std::map<std::string, std::string> ansekai::game_mail::drawn(const Template &content, const std::map<std::string, std::string> &values, const std::map<std::string, std::string> &images, bool whole)
{
    std::map<std::string, std::string> pictures;

    each_picture(content, values, images, [&](const std::string &name, const Part &part, int place, const std::string &text)
    {
        if (pictures.contains(name))
        {
            return;
        }

        if (part.type == Part::Type::Image)
        {
            pictures.emplace(name, part.height == 0 || whole ? images.at(part.image) : cut(part, place, images.at(part.image)));
            return;
        }

        bool same = true;

        each_piece(part.url, content.parameters, [](std::string_view) {}, [&same](const Parameter &) { same = false; });

        // A logo that isn't one of this game is no part of the name either, or it would show the code somebody else made with it
        std::string look = std::format("{} {} {} {} {} {} {}", part.dots, part.eyes, part.ink, part.accent, part.fill, width_of(part, place), images.contains(part.image) ? part.image : "none");

        pictures.emplace(name, same ? kept().get(look + " " + text, [&] { return qr(part, place, text, images); }) : qr(part, place, text, images));
    });

    return pictures;
}
