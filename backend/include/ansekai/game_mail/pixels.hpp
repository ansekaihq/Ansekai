#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The points of a picture. A QR code is drawn here, with the logo of a game in it, and a picture is cut to the shape it has in a mail: too many mail apps
// would press it together instead of cutting it
namespace ansekai::game_mail
{
    struct Pixels
    {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> data; // Red, green, blue and how much of it covers what is below, for every point
    };

    // Unpack a PNG of 8 bits for a color without steps, what the panel makes of any picture. Nothing for every other one, and for one that isn't whole
    std::optional<Pixels> read_png(std::string_view png);

    std::string write_png(const Pixels &pixels);

    // The middle of a picture, as wide for its height as it is told
    Pixels cut_to(const Pixels &pixels, double ratio);

    // A picture in a box, as large as it fits and with nothing around it
    Pixels fit_into(const Pixels &pixels, int width, int height);
} // namespace ansekai::game_mail
