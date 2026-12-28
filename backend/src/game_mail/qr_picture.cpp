#include "ansekai/game_mail/qr.hpp"

#include <algorithm>
#include <cmath>
#include <map>

/**
 * Usings
 */
using ansekai::game_mail::Modules;
using ansekai::game_mail::Pixels;

/**
 * Constants
 */
constexpr int kQuiet = 4;       // The empty squares around a code, a camera finds its edge by them
constexpr int kSamples = 4;     // Looks into a point on each side, for smooth edges
constexpr int kLeastScale = 4;
constexpr int kMostPoints = 640; // Of a side: it is drawn for each player anew
constexpr double kHole = 0.22;  // Of a side: with the squares of a corner that is less than a third of what a strong code can lose

namespace
{
    using Color = std::array<double, 3>;

    // A box with a radius for each of its corners, from the top left one around
    struct Box
    {
        double x;
        double y;
        double side;
        std::array<double, 4> radii;

        bool holds(double px, double py) const
        {
            double dx = px - x;
            double dy = py - y;

            if (dx < 0 || dy < 0 || dx > side || dy > side)
            {
                return false;
            }

            bool right = dx > side / 2;
            bool below = dy > side / 2;
            double radius = radii[below ? (right ? 2 : 3) : (right ? 1 : 0)];
            double across = radius - (right ? side - dx : dx);
            double down = radius - (below ? side - dy : dy);

            return across <= 0 || down <= 0 || across * across + down * down <= radius * radius;
        }
    };

    Color color_of(const std::string &hex)
    {
        auto part = [&hex](std::size_t at) { return static_cast<double>(std::stoi(hex.substr(at, 2), nullptr, 16)); };

        return {part(1), part(3), part(5)};
    }

    // Paint over some points, by how much of each a shape covers
    struct Canvas
    {
        Pixels pixels;

        Canvas(int side, const Color &fill) : pixels{.width = side, .height = side, .data = std::vector<uint8_t>(static_cast<std::size_t>(side) * side * 4, 255)}
        {
            for (std::size_t at = 0; at < pixels.data.size(); at++)
            {
                pixels.data[at] = at % 4 == 3 ? 255 : static_cast<uint8_t>(fill[at % 4]);
            }
        }

        void mix(int x, int y, const Color &color, double cover)
        {
            uint8_t *to = pixels.data.data() + (static_cast<std::size_t>(y) * pixels.width + x) * 4;

            for (std::size_t index = 0; index < 3; index++)
            {
                to[index] = static_cast<uint8_t>(std::lround(to[index] + (color[index] - to[index]) * cover));
            }
        }

        template <typename Inside> static double cover(int x, int y, Inside inside)
        {
            int hits = 0;

            for (int sample = 0; sample < kSamples * kSamples; sample++)
            {
                hits += inside(x + (sample % kSamples + 0.5) / kSamples, y + (sample / kSamples + 0.5) / kSamples) ? 1 : 0;
            }

            return static_cast<double>(hits) / (kSamples * kSamples);
        }
    };

    // The same few shapes stand in a code hundreds of times, each is worked out once
    class Dots
    {
    public:
        Dots(std::string shape, int scale) : shape_(std::move(shape)), scale_(scale) {}

        void draw(Canvas &canvas, const Modules &modules, int x, int y, const Color &ink)
        {
            // Smooth ones are round where nothing stands beside them
            auto free = [&](int dx, int dy) { return !modules.at(x + dx, y) && !modules.at(x, y + dy); };
            int round = shape_ != "smooth" ? 0 : free(-1, -1) | free(1, -1) << 1 | free(1, 1) << 2 | free(-1, 1) << 3;
            const std::vector<double> &tile = tile_of(round);

            for (int point = 0; point < scale_ * scale_; point++)
            {
                if (tile[point] > 0)
                {
                    canvas.mix((x + kQuiet) * scale_ + point % scale_, (y + kQuiet) * scale_ + point / scale_, ink, tile[point]);
                }
            }
        }

    private:
        const std::vector<double> &tile_of(int round)
        {
            auto [tile, added] = tiles_.try_emplace(round);

            if (added)
            {
                // A thin gap shows the dots. A wider one, or rounder corners, and photos from the side fail to read
                double size = shape_ == "soft" || shape_ == "round" ? 0.96 : 1;
                double radius = shape_ == "soft" ? 0.3 : 0.48;
                auto corner = [&](int index) { return shape_ == "square" ? 0 : shape_ != "smooth" ? radius : round >> index & 1 ? 0.5 : 0; };
                double edge = (1 - size) / 2 * scale_;
                Box box{.x = edge, .y = edge, .side = size * scale_, .radii = {corner(0) * scale_, corner(1) * scale_, corner(2) * scale_, corner(3) * scale_}};

                for (int point = 0; point < scale_ * scale_; point++)
                {
                    tile->second.push_back(Canvas::cover(point % scale_, point / scale_, [&box](double px, double py) { return box.holds(px, py); }));
                }
            }

            return tile->second;
        }

        std::string shape_;
        int scale_;
        std::map<int, std::vector<double>> tiles_;
    };

    // One of the three corners: a ring of seven squares and a box of three in it
    void draw_eye(Canvas &canvas, const std::string &shape, int left, int top, bool right, bool below, int scale, const Color &color)
    {
        auto box = [&](double inset, double radius)
        {
            double side = 7 - inset * 2;
            double most = shape == "round" ? side / 2 : shape == "square" ? 0 : radius;
            std::array<double, 4> radii;

            radii.fill(most * scale);

            // A drop points to the middle of the code
            if (shape == "drop")
            {
                radii[below ? 1 : right ? 3 : 2] = 0;
            }

            return Box{.x = (left + kQuiet + inset) * scale, .y = (top + kQuiet + inset) * scale, .side = side * scale, .radii = radii};
        };
        double soft = shape == "drop" ? 2.8 : 2.2;
        Box outer = box(0, soft);
        Box inner = box(1, soft - 1);
        Box middle = box(2, shape == "drop" ? 1.4 : 1);

        for (int point = 0; point < 49 * scale * scale; point++)
        {
            int x = (left + kQuiet) * scale + point % (7 * scale);
            int y = (top + kQuiet) * scale + point / (7 * scale);
            double cover = Canvas::cover(x, y, [&](double px, double py) { return (outer.holds(px, py) && !inner.holds(px, py)) || middle.holds(px, py); });

            if (cover > 0)
            {
                canvas.mix(x, y, color, cover);
            }
        }
    }

    // The empty squares in the middle, an odd number stands on whole ones
    int hole_of(const Modules &modules)
    {
        return std::max(5, static_cast<int>(std::lround(modules.side * kHole)) | 1);
    }
} // namespace

/**
 * The points of a square
 */
int ansekai::game_mail::qr_scale(const Modules &modules, int points)
{
    int whole = modules.side + kQuiet * 2;

    // Twice as many as the mail shows, for the screens of phones
    return std::max(kLeastScale, std::min((points * 2 + whole - 1) / whole, kMostPoints / whole));
}

/**
 * The points of a logo
 */
int ansekai::game_mail::qr_logo_side(const Modules &modules, int scale)
{
    return (hole_of(modules) - 1) * scale; // Half a square stays free around it
}

/**
 * Draw a QR code
 */
Pixels ansekai::game_mail::draw_qr(const Modules &modules, const QrLook &look, const Pixels *logo, int scale)
{
    int side = modules.side;
    int hole = logo != nullptr ? hole_of(modules) : 0;
    int start = (side - hole) / 2;
    Canvas canvas((side + kQuiet * 2) * scale, color_of(look.fill));
    Color ink = color_of(look.ink);
    Dots dots(look.dots, scale);
    Modules left = modules; // Without the corners and the place of the logo: smooth dots end where those begin

    for (int y = 0; y < side; y++)
    {
        for (int x = 0; x < side; x++)
        {
            bool eye = (x < 7 && y < 7) || (x >= side - 7 && y < 7) || (x < 7 && y >= side - 7);
            bool below = x >= start && x < start + hole && y >= start && y < start + hole;

            left.dark[static_cast<std::size_t>(y) * side + x] &= !eye && !below;
        }
    }

    for (int y = 0; y < side; y++)
    {
        for (int x = 0; x < side; x++)
        {
            if (left.at(x, y))
            {
                dots.draw(canvas, left, x, y, ink);
            }
        }
    }

    Color accent = color_of(look.accent);

    draw_eye(canvas, look.eyes, 0, 0, false, false, scale, accent);
    draw_eye(canvas, look.eyes, side - 7, 0, true, false, scale, accent);
    draw_eye(canvas, look.eyes, 0, side - 7, false, true, scale, accent);

    if (logo != nullptr)
    {
        int edge = (start + kQuiet) * scale + scale / 2;
        Box box{.x = 0, .y = 0, .side = static_cast<double>(logo->width), .radii = {}};

        box.radii.fill(look.dots == "square" ? 0 : logo->width * 0.2);

        for (int point = 0; point < logo->width * logo->height; point++)
        {
            int x = point % logo->width;
            int y = point / logo->width;
            const uint8_t *from = logo->data.data() + static_cast<std::size_t>(point) * 4;

            canvas.mix(edge + x, edge + y, {static_cast<double>(from[0]), static_cast<double>(from[1]), static_cast<double>(from[2])},
                       from[3] / 255.0 * Canvas::cover(x, y, [&box](double px, double py) { return box.holds(px, py); }));
        }
    }

    return std::move(canvas.pixels);
}
