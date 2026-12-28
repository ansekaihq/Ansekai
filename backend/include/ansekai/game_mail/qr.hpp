#pragma once

#include "ansekai/game_mail/pixels.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// QR codes for mails. A mail runs nothing and most apps draw no SVG, so the server draws one as a PNG for each player
namespace ansekai::game_mail
{
    inline constexpr std::size_t kMaxQrText = 200; // Bytes: more makes squares too small for a camera in front of a screen

    // Which of its squares are dark
    struct Modules
    {
        int side = 0;
        std::vector<char> dark;

        // Nothing is dark outside of it
        bool at(int x, int y) const { return x >= 0 && y >= 0 && x < side && y < side && dark[static_cast<std::size_t>(y) * side + x] != 0; }
    };

    // Write a text as a QR code. A strong one can be read with 30% of it covered, by a logo for example, any other one with 15%. Nothing for a text that is
    // empty or too long
    std::optional<Modules> qr_modules(std::string_view text, bool strong);

    inline constexpr std::array<std::string_view, 4> kQrDots{"square", "soft", "round", "smooth"}; // Smooth ones flow into each other
    inline constexpr std::array<std::string_view, 4> kQrEyes{"square", "soft", "round", "drop"};   // The three corners a camera looks for

    struct QrLook
    {
        std::string dots;
        std::string eyes;
        std::string ink;
        std::string accent; // Of the three corners
        std::string fill;
    };

    // How many of its points a square gets when the code is as wide as this in a mail, and how many the place of a logo has then
    int qr_scale(const Modules &modules, int points);
    int qr_logo_side(const Modules &modules, int scale);

    // Draw it, with a logo of that size in its middle or without one
    Pixels draw_qr(const Modules &modules, const QrLook &look, const Pixels *logo, int scale);
} // namespace ansekai::game_mail
