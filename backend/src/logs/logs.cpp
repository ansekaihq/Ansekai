#include "ansekai/logs/logs.hpp"

#include "ansekai/scylla/scylla.hpp"

#include <chrono>
#include <format>
#include <map>
#include <set>

/**
 * Usings
 */
using ansekai::db::Database;
using ansekai::logs::Line;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int kKeptLines = 500;  // For each game on a server without ScyllaDB
constexpr int kShownLines = 100;
constexpr int kDaysBack = 30;    // As long as ScyllaDB keeps a line

namespace
{
    std::string day_of(std::chrono::system_clock::time_point time)
    {
        return std::format("{:%Y-%m-%d}", std::chrono::floor<std::chrono::days>(time));
    }

    // The tables of a server without ScyllaDB, the names of their columns differ a little
    std::string_view table_of(std::string_view source)
    {
        return source == "loop" ? "loop_logs" : source == "room" ? "room_logs" : source == "cheat" ? "cheat_logs" : "plugin_logs";
    }

    std::string_view name_column(std::string_view source)
    {
        return source == "loop" ? "loop_name" : source == "room" || source == "cheat" ? "template_name" : "plugin";
    }

    // The size of the UTF-8 letter at index, 0 when the bytes there aren't one: no overlong forms, no surrogates, nothing above U+10FFFF
    std::size_t letter_size(std::string_view text, std::size_t index)
    {
        auto byte = static_cast<unsigned char>(text[index]);
        std::size_t size = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 0;

        if (size == 0 || text.size() - index < size)
        {
            return 0;
        }

        uint32_t point = size == 1 ? byte : byte & (0x7F >> size);

        for (std::size_t next = 1; next < size; next++)
        {
            auto part = static_cast<unsigned char>(text[index + next]);

            if ((part & 0xC0) != 0x80)
            {
                return 0;
            }

            point = (point << 6) | (part & 0x3F);
        }

        constexpr uint32_t kSmallest[] = {0, 0, 0x80, 0x800, 0x10000};

        return point < kSmallest[size] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF) ? 0 : size;
    }

    // Code prints any bytes, a line cut at its size can end in half a letter, and the databases take only UTF-8 text without a zero byte
    // A line they refuse would come back on every flush and hold up the ones after it, so what isn't text becomes the sign for it
    std::string readable(std::string_view text)
    {
        std::string out;

        out.reserve(text.size());

        for (std::size_t index = 0; index < text.size();)
        {
            std::size_t size = letter_size(text, index);

            if (size == 0 || text[index] == '\0')
            {
                out += "\xEF\xBF\xBD";
                index++;
                continue;
            }

            out.append(text, index, size);
            index += size;
        }

        return out;
    }

    std::string iso_time(int64_t milliseconds)
    {
        auto time = std::chrono::sys_seconds(std::chrono::seconds(milliseconds / 1000));

        return std::format("{:%Y-%m-%dT%H:%M:%SZ}", time);
    }
} // namespace

/**
 * Keep lines
 */
bool ansekai::logs::write(Database &database, std::string_view source, const std::vector<Line> &given)
{
    std::vector<Line> lines = given;

    for (Line &line : lines)
    {
        line.name = readable(line.name);
        line.message = readable(line.message);
    }

    if (ansekai::scylla::enabled())
    {
        std::string day = day_of(std::chrono::system_clock::now());
        bool kept = true;

        for (const Line &line : lines)
        {
            kept = ansekai::scylla::query("INSERT INTO game_logs (game, source, day, at, name, failed, message) VALUES (?, ?, ?, now(), ?, ?, ?)",
                                          {ansekai::scylla::Uuid{line.game_id}, std::string(source), day, line.name, line.failed, line.message})
                       .has_value() &&
                   kept;
        }

        return kept;
    }

    std::set<std::string> games;
    std::string insert = std::format("INSERT INTO {} (game_id, {}, failed, message) SELECT id, $2, $3, $4 FROM games WHERE id = $1", table_of(source), name_column(source));

    // A game that was deleted since has no use for its lines
    for (const Line &line : lines)
    {
        database.query(insert, {line.game_id, line.name, line.failed ? "true" : "false", line.message});
        games.insert(line.game_id);
    }

    for (const std::string &game : games)
    {
        database.query(std::format("DELETE FROM {0} WHERE game_id = $1 AND id < (SELECT id FROM {0} WHERE game_id = $1 ORDER BY id DESC OFFSET $2 LIMIT 1)", table_of(source)),
                       {game, std::to_string(kKeptLines)});
    }

    return true;
}

/**
 * The newest lines of a game
 */
json ansekai::logs::recent(Database &database, std::string_view source, const std::string &game_id)
{
    json lines = json::array();

    if (ansekai::scylla::enabled())
    {
        auto now = std::chrono::system_clock::now();

        // A day at a time from today, a quiet game is found in a few small reads
        for (int back = 0; back < kDaysBack && static_cast<int>(lines.size()) < kShownLines; back++)
        {
            auto rows = ansekai::scylla::query(std::format("SELECT name, failed, message, toTimestamp(at) FROM game_logs WHERE game = ? AND source = ? AND day = ? LIMIT {}",
                                                           kShownLines - static_cast<int>(lines.size())),
                                               {ansekai::scylla::Uuid{game_id}, std::string(source), day_of(now - std::chrono::days(back))});

            if (!rows)
            {
                break;
            }

            for (const auto &row : *rows)
            {
                lines.push_back({{"name", row[0].value_or("")}, {"failed", row[1] == "true"}, {"message", row[2].value_or("")}, {"at", iso_time(std::stoll(row[3].value_or("0")))}});
            }
        }

        return lines;
    }

    for (const auto &row : database.query(std::format("SELECT {}, failed, message, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
                                                      "FROM {} WHERE game_id = $1 ORDER BY id DESC LIMIT $2",
                                                      name_column(source), table_of(source)),
                                          {game_id, std::to_string(kShownLines)}))
    {
        lines.push_back({{"name", *row[0]}, {"failed", *row[1] == "t"}, {"message", *row[2]}, {"at", *row[3]}});
    }

    return lines;
}

/**
 * Drop the old lines of a server without ScyllaDB
 */
void ansekai::logs::sweep(Database &database)
{
    for (std::string_view source : {"plugin", "loop", "room", "cheat"})
    {
        database.query(std::format("DELETE FROM {} WHERE created_at < now() - make_interval(days => $1)", table_of(source)), {std::to_string(kDaysBack)});
    }
}
