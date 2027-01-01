#include "ansekai/storage/storage.hpp"

#include "ansekai/auth/crypto.hpp"
#include "ansekai/auth/plans.hpp"
#include "ansekai/core/disk.hpp"
#include "ansekai/core/json.hpp"
#include "ansekai/data/data.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/site/alerts.hpp"
#include "ansekai/usage/usage.hpp"

#include "tsunagi/tsunagi.hpp"
#include "kura/kura.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <format>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>

/**
 * Usings
 */
using ansekai::core::thread_loop;
using ansekai::core::wait_for;
using ansekai::db::Database;
using ansekai::db::Row;
using ansekai::db::Transaction;
using ansekai::db::Value;
using ansekai::storage::Commit;
using ansekai::storage::File;
using ansekai::storage::FilePage;
using ansekai::storage::NewFile;
using ansekai::storage::Settings;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int64_t kMinFileSize = 1000;
constexpr int kMaxFilesPerPlayer = 10000;
constexpr int64_t kMinFiles = 10000;           // Files an account may have on every plan, in all of its games on this server
constexpr int64_t kBytesForFile = 16 * 1024;   // And one more for this much of the cloud saves of the plan: the store keeps the name of every file in memory
constexpr int kMaxFoldersInGame = 10000;       // Empty folders the panel made
constexpr int kSweepBatch = 200;
constexpr std::chrono::seconds kSweepPeriod(5);
constexpr int kCompactEvery = 120;     // Sweeps
constexpr int kCompactInNeed = 6;      // Sweeps while the disk is short of space
constexpr int kShareEvery = 12;        // Sweeps, a minute
constexpr std::chrono::seconds kSweepFor(3);                              // The work of one sweep, more than a client can throw away in a period
constexpr uint64_t kMostWaitingOfGame = uint64_t(2) * 1024 * 1024 * 1024; // Bytes of deleted files that wait for one game,
constexpr int kMostFilesWaiting = 10000;                                  // and how many: the store keeps the name of every one in memory
constexpr int kMostFilesOfAccount = 50000;                                // Of all games of an account together, also of those it deleted
constexpr std::size_t kMostRefused = 100000;
constexpr std::size_t kLookPage = 1000; // Objects or rows that are compared in one step, a step runs with a sweep
constexpr std::chrono::minutes kFirstLook(10); // The first comparison comes this long after the start
constexpr std::uintmax_t kShortShare = 10;     // A tenth of the disk above the reserve is where deleted bytes stop waiting
constexpr double kCompactBelow = 0.5; // A segment with less live bytes than this is rewritten
constexpr std::size_t kMaxContentTypeSize = 127;
constexpr std::uintmax_t kMaxReserve = 512ull * 1024 * 1024; // Space uploads leave free: the log of the store and a compaction need it
constexpr std::uintmax_t kReserveShare = 20;                   // A small disk keeps a twentieth of itself instead

#define ANSEKAI_FILE_COLUMNS "id, game_id, COALESCE(owner_id::text, ''), name, content_type, size, etag, access, folder, object, " \
                             "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                             "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    std::shared_ptr<kura::Store> opened_store;
    std::string opened_path;

    std::mutex refused_mutex;
    std::vector<NewFile> refused; // Their bytes are in the store and no file has them, the next sweep tells the database

    File file_from(const Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], std::stoll(*row[5]), *row[6], *row[7], *row[8], *row[9], *row[10], *row[11]};
    }

    std::string signature_of(Database &database, const File &file, std::string_view expires)
    {
        std::string key = ansekai::players::token_settings(database, file.game_id).keys.secret;
        // A link is of the file as it was: new bytes or another access end every link made before
        std::string data = file.id + "." + std::string(expires) + "." + file.etag + "." + file.access;
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned int size = 0;

        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), reinterpret_cast<const unsigned char *>(data.data()), data.size(), out, &size);

        std::string hex;

        for (unsigned int index = 0; index < size; index++)
        {
            hex += std::format("{:02x}", out[index]);
        }

        return hex;
    }

    int64_t unix_now()
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }
} // namespace

/**
 * Open the store of the files
 */
void ansekai::storage::open(const std::string &path)
{
    // Two programs on one store write over each other, like a server and a program that brings the files of a copy back. The folder stays locked until this
    // process is gone, however it ends
    std::error_code error;
    std::filesystem::create_directories(path, error);
    int folder = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (folder >= 0 && ::flock(folder, LOCK_EX | LOCK_NB) != 0)
    {
        ::close(folder);
        throw std::runtime_error("the file store in " + path + " is open in another program, like in a server that still runs");
    }

    tsunagi::Loop loop({.entries = 64});

    auto store = wait_for<std::shared_ptr<kura::Store>>(loop, [&path, &loop](kura::Callback<std::shared_ptr<kura::Store>> done)
    {
        kura::Store::open(loop, {.path = path}, std::move(done));
    });

    if (!store)
    {
        throw std::runtime_error(std::string("the file store can't open: ") + kura::describe(store.error()));
    }

    if (!std::ranges::contains((*store)->buckets(), std::string(kBucket)))
    {
        auto made = wait_for<void>(loop, [&store, &loop](kura::DoneCallback done) { (*store)->create_bucket(loop, kBucket, std::move(done)); });

        if (!made)
        {
            throw std::runtime_error(std::string("the file store can't make its bucket: ") + kura::describe(made.error()));
        }
    }

    opened_store = std::move(*store);
    opened_path = path;

    // The store goes on with what it could read. It keeps the rest aside and shrinks nothing until the next start
    if (uint64_t unread = opened_store->stats().unread_records; unread > 0)
    {
        std::cerr << "the log of the file store is broken, " << unread << " changes were not read" << std::endl;
        ansekai::site::alerts::tell("The log of the file store is broken",
                                    std::format("{} changes were not read, the log with the broken place stays in {} as .log.broken. After a power cut nobody was told that they were "
                                                "kept; without one the disk may be failing, look at it and at the last copy of the files. Restart the server once you looked: until then the "
                                                "space of deleted files doesn't come back", unread, path + "/log"));
    }
}

/**
 * Is the disk of the files nearly out of space
 */
bool ansekai::storage::disk_full()
{
    return !has_room(0);
}

/**
 * Do the bytes fit on the disk of the files and leave the reserve free
 */
namespace
{
    std::mutex reserved_mutex;
    uint64_t reserved_total = 0;
    std::unordered_map<std::string, uint64_t> reserved_of; // By account
} // namespace

/**
 * Give the room of an upload back
 */
ansekai::storage::Reservation::~Reservation()
{
    std::scoped_lock lock(reserved_mutex);

    reserved_total -= std::min(reserved_total, bytes);

    if (auto found = reserved_of.find(account); found != reserved_of.end() && (found->second -= std::min(found->second, bytes)) == 0)
    {
        reserved_of.erase(found);
    }
}

/**
 * Hold room for an upload
 */
std::shared_ptr<ansekai::storage::Reservation> ansekai::storage::reserve(uint64_t bytes, const std::string &account, int64_t account_used, int64_t account_limit,
                                                                           std::string &refusal)
{
    std::scoped_lock lock(reserved_mutex);
    uint64_t of_account = reserved_of.contains(account) ? reserved_of.at(account) : 0;

    // A sum that runs over would look small
    if (bytes > std::numeric_limits<int64_t>::max() - reserved_total || !has_room(reserved_total + bytes))
    {
        refusal = "disk_full";
        return nullptr;
    }

    if (static_cast<int64_t>(of_account + bytes) > account_limit - account_used)
    {
        refusal = "storage_full";
        return nullptr;
    }

    reserved_total += bytes;
    reserved_of[account] += bytes;

    auto reservation = std::make_shared<Reservation>();

    reservation->bytes = bytes;
    reservation->account = account;

    return reservation;
}

bool ansekai::storage::has_room(uint64_t bytes)
{
    std::error_code error;
    auto space = std::filesystem::space(opened_path, error);

    // A disk that can't be asked isn't refused, the write tells
    if (error)
    {
        return true;
    }

    std::uintmax_t reserve = std::min(kMaxReserve, space.capacity / kReserveShare);

    return space.available >= reserve && space.available - reserve >= bytes;
}

/**
 * Get the store of the files
 */
kura::Store &ansekai::storage::store()
{
    return *opened_store;
}

/**
 * Is the text a known access name
 */
bool ansekai::storage::known_access(std::string_view access)
{
    return access == "private" || access == "players" || access == "public";
}

/**
 * Is the text a good file name
 */
bool ansekai::storage::valid_name(std::string_view name)
{
    if (name.empty() || name.size() > kMaxNameSize)
    {
        return false;
    }

    // A name goes into headers and into the panel, a control character could break either
    return std::ranges::none_of(name, [](char letter) { return static_cast<unsigned char>(letter) < 0x20 || letter == 0x7f || letter == '"' || letter == '\\'; });
}

/**
 * Clean a folder path
 */
std::optional<std::string> ansekai::storage::clean_folder(std::string_view folder)
{
    while (folder.starts_with('/'))
    {
        folder.remove_prefix(1);
    }

    while (folder.ends_with('/'))
    {
        folder.remove_suffix(1);
    }

    if (folder.size() > kMaxFolderSize)
    {
        return std::nullopt;
    }

    int depth = 0;
    std::string_view rest = folder;

    while (!rest.empty())
    {
        std::size_t slash = rest.find('/');
        std::string_view part = rest.substr(0, slash);

        // A part can't be empty or a step up, a name like that would point somewhere else
        if (part.empty() || part.size() > kMaxFolderPart || part == "." || part == ".." || part.front() == ' ' || part.back() == ' ' || ++depth > kMaxFolderDepth)
        {
            return std::nullopt;
        }

        if (std::ranges::any_of(part, [](char letter) { return static_cast<unsigned char>(letter) < 0x20 || letter == 0x7f || letter == '\\'; }))
        {
            return std::nullopt;
        }

        rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1);
    }

    return std::string(folder);
}

/**
 * Is the text a good content type
 */
bool ansekai::storage::valid_content_type(std::string_view type)
{
    std::size_t slash = type.find('/');

    if (type.empty() || type.size() > kMaxContentTypeSize || slash == 0 || slash == std::string_view::npos || slash + 1 == type.size())
    {
        return false;
    }

    // It goes back out as a header, so only the letters of a header value
    return std::ranges::all_of(type, [](char letter) { return std::isalnum(static_cast<unsigned char>(letter)) || std::string_view("/+-.;= _").find(letter) != std::string_view::npos; });
}

/**
 * Read the settings of the module
 */
Settings ansekai::storage::parse_settings(const std::string &text)
{
    Settings settings;
    json value = ansekai::core::parse_json(text);

    if (!value.is_object())
    {
        return settings;
    }

    if (auto field = value.find("playerUploads"); field != value.end() && field->is_boolean())
    {
        settings.player_uploads = field->get<bool>();
    }

    if (auto field = value.find("maxFileSize"); field != value.end() && field->is_number_integer() && field->get<int64_t>() >= kMinFileSize)
    {
        settings.max_file_size = field->get<int64_t>();
    }

    if (auto field = value.find("defaultAccess"); field != value.end() && field->is_string() && known_access(field->get<std::string>()))
    {
        settings.default_access = field->get<std::string>();
    }

    if (auto field = value.find("fileRoad"); field != value.end() && field->is_string() && known_file_road(field->get<std::string>()))
    {
        settings.file_road = field->get<std::string>();
    }

    if (auto field = value.find("maxFilesPerPlayer"); field != value.end() && field->is_number_integer() && field->get<int64_t>() >= 1 && field->get<int64_t>() <= kMaxFilesPerPlayer)
    {
        settings.max_files_per_player = field->get<int>();
    }

    return settings;
}

/**
 * Know a road of files
 */
bool ansekai::storage::known_file_road(std::string_view road)
{
    return road == "auto" || road == "http" || road == "websocket" || road == "webtransport";
}

/**
 * Where the bytes of files go
 */
std::string ansekai::storage::file_road(const Settings &settings, std::string_view mode)
{
    return settings.file_road != "auto" ? settings.file_road : std::string(mode);
}

/**
 * Get the biggest file the game takes
 */
int64_t ansekai::storage::max_file_size(Database &database, const std::string &game_id, const Settings &settings)
{
    auto rows = database.query("SELECT u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id});

    if (rows.empty())
    {
        return 0;
    }

    return std::min(settings.max_file_size, ansekai::auth::plan_or_free(*rows.front()[0]).max_file_size);
}

/**
 * Get a file
 */
std::optional<File> ansekai::storage::find_file(Database &database, const std::string &id)
{
    auto rows = database.query("SELECT " ANSEKAI_FILE_COLUMNS " FROM storage_files WHERE id = $1", {id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    return file_from(rows.front());
}

/**
 * Get the files of a game from the newest
 */
FilePage ansekai::storage::list_files(Database &database, const std::string &game_id, const std::optional<std::string> &owner_id, const std::optional<std::string> &folder,
                                      const std::string &after, int limit, bool shared_only)
{
    // One more row tells if there is a next page. The private files of another player are left out here, before the page and its cursor
    // are cut, so neither tells anything about them
    auto rows = database.query("SELECT " ANSEKAI_FILE_COLUMNS " FROM storage_files f WHERE game_id = $1 AND ($2::uuid IS NULL OR owner_id = $2::uuid) "
                               "AND ($3::uuid IS NULL OR (created_at, id) < (SELECT created_at, id FROM storage_files WHERE id = $3::uuid)) "
                               "AND ($5::text IS NULL OR folder = $5) AND (NOT $6 OR access <> 'private') "
                               "ORDER BY created_at DESC, id DESC LIMIT $4",
                               {game_id, owner_id ? Value(*owner_id) : std::nullopt, after.empty() ? std::nullopt : Value(after), std::to_string(limit + 1),
                                folder ? Value(*folder) : std::nullopt, shared_only ? "true" : "false"});

    FilePage page;

    for (const Row &row : rows)
    {
        if (static_cast<int>(page.files.size()) == limit)
        {
            page.next = page.files.back().id;
            break;
        }

        page.files.push_back(file_from(row));
    }

    return page;
}

/**
 * Get the folders right under a folder
 */
std::vector<ansekai::storage::Folder> ansekai::storage::list_folders(Database &database, const std::string &game_id, const std::optional<std::string> &owner_id,
                                                                     const std::string &folder, bool shared_only)
{
    std::string prefix = folder.empty() ? "" : folder + "/";

    // Empty folders of the panel belong to nobody, a player only sees where its own files are
    auto rows = database.query("WITH paths AS ("
                               "SELECT folder AS path, size FROM storage_files WHERE game_id = $1 AND ($2::uuid IS NULL OR owner_id = $2::uuid) AND (NOT $4 OR access <> 'private') "
                               "UNION ALL SELECT path, NULL FROM storage_folders WHERE game_id = $1 AND $2::uuid IS NULL) "
                               "SELECT split_part(substr(path, length($3) + 1), '/', 1) AS name, count(size), COALESCE(sum(size), 0) FROM paths "
                               "WHERE length(path) > length($3) AND left(path, length($3)) = $3 "
                               "GROUP BY 1 ORDER BY lower(split_part(substr(path, length($3) + 1), '/', 1)), 1",
                               {game_id, owner_id ? Value(*owner_id) : std::nullopt, prefix, shared_only ? "true" : "false"});

    std::vector<Folder> folders;

    for (const Row &row : rows)
    {
        folders.push_back({*row[0], prefix + *row[0], std::stoll(*row[1]), std::stoll(*row[2])});
    }

    return folders;
}

/**
 * Make an empty folder
 */
bool ansekai::storage::make_folder(Database &database, const std::string &game_id, const std::string &path)
{
    Transaction transaction(database);

    ansekai::db::line_up(database, "folders:" + game_id);

    if (std::stoi(*database.query("SELECT count(*) FROM storage_folders WHERE game_id = $1", {game_id}).front()[0]) >= kMaxFoldersInGame)
    {
        return false;
    }

    database.query("INSERT INTO storage_folders (game_id, path) VALUES ($1, $2) ON CONFLICT DO NOTHING", {game_id, path});
    transaction.commit();

    return true;
}

/**
 * Move a folder and everything inside it
 */
bool ansekai::storage::move_folder(Database &database, const std::string &game_id, const std::string &from, const std::string &to)
{
    if (from.empty() || to.empty() || to == from || to.starts_with(from + "/"))
    {
        return false;
    }

    Transaction transaction(database);

    database.query("UPDATE storage_files SET folder = $3 || substr(folder, length($2) + 1), updated_at = now() "
                   "WHERE game_id = $1 AND (folder = $2 OR left(folder, length($2) + 1) = $2 || '/')",
                   {game_id, from, to});
    database.query("INSERT INTO storage_folders (game_id, path) SELECT game_id, $3 || substr(path, length($2) + 1) FROM storage_folders "
                   "WHERE game_id = $1 AND (path = $2 OR left(path, length($2) + 1) = $2 || '/') ON CONFLICT DO NOTHING",
                   {game_id, from, to});
    database.query("DELETE FROM storage_folders WHERE game_id = $1 AND (path = $2 OR left(path, length($2) + 1) = $2 || '/')", {game_id, from});
    transaction.commit();

    return true;
}

/**
 * Delete a folder with every file inside it
 */
int64_t ansekai::storage::delete_folder(Database &database, const std::string &game_id, const std::string &path)
{
    if (path.empty())
    {
        return 0;
    }

    Transaction transaction(database);

    ansekai::data::line_up(database, game_id, "");

    auto rows = database.query("WITH gone AS (DELETE FROM storage_files WHERE game_id = $1 AND (folder = $2 OR left(folder, length($2) + 1) = $2 || '/') RETURNING 1) "
                               "SELECT count(*) FROM gone",
                               {game_id, path});

    database.query("DELETE FROM storage_folders WHERE game_id = $1 AND (path = $2 OR left(path, length($2) + 1) = $2 || '/')", {game_id, path});
    transaction.commit();

    return std::stoll(*rows.front()[0]);
}

/**
 * Prepare an upload
 */
NewFile ansekai::storage::begin_file(Database &database, NewFile file)
{
    if (file.id.empty())
    {
        file.id = *database.query("SELECT gen_random_uuid()::text").front()[0];
    }

    file.object = ansekai::db::id(file.game_id) + "/" + ansekai::db::id(file.id) + "/" + ansekai::auth::random_token(8);

    // A day is longer than any upload may take, the commit takes the row away before that
    database.query("INSERT INTO storage_trash (object, due_at) VALUES ($1, now() + interval '1 day')", {file.object});

    return file;
}

/**
 * Make an upload visible
 */
Commit ansekai::storage::commit_file(Database &database, const NewFile &file, int64_t size, const std::string &etag, const Settings &settings, File &result)
{
    Transaction transaction(database);
    Value owner = file.owner_id.empty() ? std::nullopt : Value(file.owner_id);

    // Locking the player puts its uploads in one line, two of them can't both take the last place
    ansekai::data::line_up(database, file.game_id, file.owner_id);

    if (owner && !file.replace)
    {
        auto count = database.query("SELECT count(*) FROM storage_files WHERE game_id = $1 AND owner_id = $2", {file.game_id, file.owner_id});

        if (std::stoi(*count.front()[0]) >= settings.max_files_per_player)
        {
            return Commit::TooManyFiles;
        }
    }

    ansekai::db::Rows rows;

    if (file.replace)
    {
        rows = database.query("UPDATE storage_files SET name = COALESCE(NULLIF($3, ''), name), content_type = $4, size = $5, etag = $6, object = $7, updated_at = now() "
                              "WHERE id = $1 AND game_id = $2 AND ($8::uuid IS NULL OR owner_id = $8::uuid) RETURNING " ANSEKAI_FILE_COLUMNS,
                              {file.id, file.game_id, file.name, file.content_type, std::to_string(size), etag, file.object, owner});
    }
    else
    {
        rows = database.query("INSERT INTO storage_files (id, game_id, owner_id, name, content_type, size, etag, access, object, folder) "
                              "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10) RETURNING " ANSEKAI_FILE_COLUMNS,
                              {file.id, file.game_id, owner, file.name, file.content_type, std::to_string(size), etag, file.access, file.object, file.folder});
    }

    if (rows.empty())
    {
        return Commit::NotFound;
    }

    result = file_from(rows.front());

    // This holds the row of the account, the trigger does it only for a file with bytes: nobody else can move these numbers
    // Files share the cloud saves with everything else of the account
    const auto used =
        database.query("SELECT u.storage_bytes + u.file_bytes, u.plan, u.id FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1 FOR NO KEY UPDATE OF u", {file.game_id}).front();

    if (!ansekai::usage::saves_fit(database, *used[2], *used[1], std::stoll(*used[0])))
    {
        return Commit::StorageFull;
    }

    // An empty file is no bytes but still a file. The ones of a deleted game count until they are gone, or a new game in its place would have room again
    if (!file.replace)
    {
        auto count = database.query("SELECT COALESCE(sum(s.files), 0) FROM games g JOIN game_storage s ON s.game_id = g.id WHERE g.owner_id = $1 AND g.purged_at IS NULL", {*used[2]});

        if (std::stoll(*count.front()[0]) > std::max(kMinFiles, ansekai::auth::plan_or_free(*used[1]).storage_bytes / kBytesForFile))
        {
            return Commit::TooManyFiles;
        }
    }

    // Without its row in the trash the bytes are gone already, the file would point to nothing
    if (database.query("DELETE FROM storage_trash WHERE object = $1 RETURNING object", {file.object}).empty())
    {
        return Commit::NotFound;
    }

    transaction.commit();

    return Commit::Done;
}

/**
 * Give up the bytes of an upload
 */
void ansekai::storage::refuse_file(Database &database, const NewFile &file)
{
    // Nobody ever saw these bytes, they don't wait like the ones of a deleted file. A commit whose answer was lost made the file, it stays
    database.query("INSERT INTO storage_trash (object, due_at) SELECT $1, '-infinity'::timestamptz WHERE NOT EXISTS (SELECT 1 FROM storage_files WHERE id = $2 AND object = $1) "
                   "ON CONFLICT (object) DO UPDATE SET due_at = '-infinity'",
                   {file.object, file.id});
}

void ansekai::storage::refuse_later(NewFile file)
{
    std::scoped_lock lock(refused_mutex);

    // Past that they wait a day for their row in the trash
    if (refused.size() < kMostRefused)
    {
        refused.push_back(std::move(file));
    }
}

/**
 * Change the name or the access of a file
 */
bool ansekai::storage::update_file(Database &database, const std::string &game_id, const std::string &id, const std::optional<std::string> &name,
                                   const std::optional<std::string> &access, const std::optional<std::string> &folder, File &result)
{
    auto rows = database.query("UPDATE storage_files SET name = COALESCE($3, name), access = COALESCE($4, access), folder = COALESCE($5, folder), updated_at = now() "
                               "WHERE id = $1 AND game_id = $2 RETURNING " ANSEKAI_FILE_COLUMNS,
                               {id, game_id, name ? Value(*name) : std::nullopt, access ? Value(*access) : std::nullopt, folder ? Value(*folder) : std::nullopt});

    if (rows.empty())
    {
        return false;
    }

    result = file_from(rows.front());

    return true;
}

/**
 * Delete a file
 */
bool ansekai::storage::delete_file(Database &database, const std::string &game_id, const std::string &id)
{
    Transaction transaction(database);

    // The counters of the game come before its rows everywhere, two that take them in another order would wait for each other
    ansekai::data::line_up(database, game_id, "");

    bool gone = !database.query("DELETE FROM storage_files WHERE id = $1 AND game_id = $2 RETURNING id", {id, game_id}).empty();

    transaction.commit();

    return gone;
}

/**
 * Sign a link that reads a file until a time
 */
std::string ansekai::storage::sign_url(Database &database, const File &file, int64_t seconds)
{
    std::string expires = std::to_string(unix_now() + std::clamp<int64_t>(seconds, 1, kMaxUrlSeconds));

    return "/api/storage/file?id=" + file.id + "&expires=" + expires + "&signature=" + signature_of(database, file, expires);
}

/**
 * Check the signature of a link
 */
bool ansekai::storage::signature_valid(Database &database, const File &file, std::string_view expires, std::string_view signature)
{
    int64_t until = 0;
    auto [end, error] = std::from_chars(expires.data(), expires.data() + expires.size(), until);

    if (error != std::errc() || end != expires.data() + expires.size() || until < unix_now())
    {
        return false;
    }

    std::string expected = signature_of(database, file, expires);

    return expected.size() == signature.size() && CRYPTO_memcmp(expected.data(), signature.data(), expected.size()) == 0;
}

/**
 * Read a small file into memory
 */
std::optional<std::string> ansekai::storage::read_bytes(const File &file)
{
    if (file.size > static_cast<int64_t>(kMaxReadSize))
    {
        return std::nullopt;
    }

    tsunagi::Loop &loop = thread_loop();
    auto reader = store().get(loop, kBucket, file.object);

    if (!reader)
    {
        return std::nullopt;
    }

    std::string bytes(static_cast<std::size_t>(reader->remaining()), '\0');
    std::size_t filled = 0;

    while (filled < bytes.size())
    {
        auto count = wait_for<std::size_t>(loop, [&](kura::Callback<std::size_t> done)
        {
            reader->read(std::span<char>(bytes.data() + filled, bytes.size() - filled), std::move(done));
        });

        if (!count || *count == 0)
        {
            return std::nullopt;
        }

        filled += *count;
    }

    return bytes;
}

/**
 * Keep bytes under a name of their own
 */
bool ansekai::storage::put_object(const std::string &object, std::string bytes)
{
    tsunagi::Loop &loop = thread_loop();
    auto written = wait_for<kura::ObjectInfo>(loop, [&](kura::Callback<kura::ObjectInfo> done)
    {
        store().put_bytes(loop, kBucket, object, std::move(bytes), {}, std::move(done));
    });

    if (!written)
    {
        std::cerr << "storing " << object << " failed: " << kura::describe(written.error()) << std::endl;
    }

    return written.has_value();
}

/**
 * Read bytes kept under a name
 */
std::optional<std::string> ansekai::storage::get_object(const std::string &object, uint64_t max_size, std::optional<std::pair<uint64_t, uint64_t>> range)
{
    tsunagi::Loop &loop = thread_loop();
    auto reader = range ? store().get(loop, kBucket, object, kura::Range{range->first, range->second}) : store().get(loop, kBucket, object);

    if (!reader || reader->remaining() > max_size)
    {
        return std::nullopt;
    }

    std::string bytes(static_cast<std::size_t>(reader->remaining()), '\0');
    std::size_t filled = 0;

    while (filled < bytes.size())
    {
        auto count = wait_for<std::size_t>(loop, [&](kura::Callback<std::size_t> done)
        {
            reader->read(std::span<char>(bytes.data() + filled, bytes.size() - filled), std::move(done));
        });

        if (!count || *count == 0)
        {
            return std::nullopt;
        }

        filled += *count;
    }

    return bytes;
}

/**
 * The size of bytes kept under a name
 */
std::optional<uint64_t> ansekai::storage::object_size(const std::string &object)
{
    auto info = store().head(kBucket, object);

    return info ? std::optional(info->size) : std::nullopt;
}

namespace
{
    // The names this server gives to bytes: a file of a game and a file of a world. Nothing else in the store is touched
    const std::string kUuid = "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}";

    // Does a row name the object o, both look at an index
    const std::string kNamed = "CASE WHEN o ~* '^" + kUuid + "/" + kUuid + "/' "
                               "THEN EXISTS (SELECT 1 FROM storage_files f WHERE f.id = split_part(o, '/', 2)::uuid AND f.object = o) "
                               "WHEN o ~* '^worlds/" + kUuid + "/' "
                               "THEN EXISTS (SELECT 1 FROM world_versions v WHERE v.game_id = split_part(o, '/', 2)::uuid AND v.hash = split_part(o, '/', 3) "
                               "AND o = 'worlds/' || v.game_id || '/' || v.hash) "
                               "ELSE true END";

    // The bytes the disk of the files is short of, zero while it isn't close to where uploads are refused
    int64_t missing_space()
    {
        std::error_code error;
        auto space = std::filesystem::space(opened_path, error);
        auto wanted = std::min(kMaxReserve, space.capacity / kReserveShare) + space.capacity / kShortShare;

        return error || space.available >= wanted ? 0 : static_cast<int64_t>(wanted - space.available);
    }

    enum class Taken
    {
        Gone,
        Held,  // Somebody works with it now, or it isn't in the trash anymore
        Failed // The store has a problem
    };

    // Take one object out of the trash. The row stays locked until the bytes are gone: an upload that brings the same bytes again waits for it and
    // writes them after
    Taken take_out(Database &database, tsunagi::Loop &loop, const std::string &object, const std::string &keep)
    {
        Transaction transaction(database);

        if (database.query("SELECT 1 FROM storage_trash WHERE object = $1 AND due_at <= now() - $2 * interval '1 second' FOR UPDATE SKIP LOCKED", {object, keep}).empty())
        {
            return Taken::Held;
        }

        if (database.query("SELECT 1 FROM (SELECT $1::text AS o) one WHERE o ~ '/' AND " + kNamed, {object}).empty())
        {
            auto removed = wait_for<void>(loop, [&](kura::DoneCallback done) { ansekai::storage::store().remove(loop, ansekai::storage::kBucket, object, std::move(done)); });

            // Bytes that never arrived are just as gone
            if (!removed && removed.error() != kura::Error::NotFound)
            {
                std::cerr << "file sweep failed: " << kura::describe(removed.error()) << std::endl;
                return Taken::Failed;
            }
        }

        database.query("DELETE FROM storage_trash WHERE object = $1", {object});
        transaction.commit();

        return Taken::Gone;
    }

    // Take what a query finds out of the trash, a batch after the other while there is time. The query gives the object and its bytes, its last
    // value is the size of a batch. Gives the bytes that went
    int64_t take_all(Database &database, tsunagi::Loop &loop, const std::string &query, std::vector<Value> values, const std::string &keep,
                     std::chrono::steady_clock::time_point until, int64_t enough = std::numeric_limits<int64_t>::max())
    {
        int64_t bytes = 0;

        values.push_back(std::to_string(kSweepBatch));

        for (bool more = true; more;)
        {
            auto rows = database.query(query, values);
            bool any = false;

            for (const Row &row : rows)
            {
                Taken taken = take_out(database, loop, *row[0], keep);

                any = any || taken == Taken::Gone;
                bytes += taken == Taken::Gone && row[1] ? std::stoll(*row[1]) : 0;

                if (taken == Taken::Failed || bytes >= enough || std::chrono::steady_clock::now() >= until)
                {
                    return bytes;
                }
            }

            // Rows that stay where they are would come again and again
            more = any && rows.size() == static_cast<std::size_t>(kSweepBatch);
        }

        return bytes;
    }

    // What was refused while the database couldn't hear it goes now, bytes nobody can count don't stay
    void refuse_waiting(Database &database)
    {
        while (true)
        {
            std::optional<NewFile> file;

            {
                std::scoped_lock lock(refused_mutex);

                if (refused.empty())
                {
                    return;
                }

                file = std::move(refused.back());
                refused.pop_back();
            }

            try
            {
                ansekai::storage::refuse_file(database, *file);
            }
            catch (const std::exception &)
            {
                ansekai::storage::refuse_later(std::move(*file));
                throw;
            }
        }
    }

    // Rows that don't say how big they are: from before they did, and those of a world
    void learn_sizes(Database &database)
    {
        for (const Row &row : database.query("SELECT object FROM storage_trash WHERE bytes IS NULL AND due_at <= now() LIMIT $1", {std::to_string(kLookPage)}))
        {
            database.query("UPDATE storage_trash SET bytes = $2 WHERE object = $1", {*row[0], std::to_string(ansekai::storage::object_size(*row[0]).value_or(0))});
        }
    }

    // A game that writes and deletes all the time keeps so many bytes waiting at most, the oldest go before their time: they are outside of its
    // plan, and what it leaves lying takes the two days from everybody once the disk is short
    void keep_to_share(Database &database, tsunagi::Loop &loop, std::chrono::steady_clock::time_point until)
    {
        take_all(database, loop,
                 "SELECT object, bytes FROM (SELECT t.object, t.bytes, sum(t.bytes) OVER newest AS held, row_number() OVER newest AS place, "
                 "row_number() OVER (PARTITION BY COALESCE(g.owner_id::text, t.game) ORDER BY t.due_at DESC, t.object) AS of_account "
                 "FROM storage_trash t LEFT JOIN games g ON g.id::text = t.game "
                 "WHERE t.due_at <= now() AND t.due_at > '-infinity' WINDOW newest AS (PARTITION BY t.game ORDER BY t.due_at DESC, t.object)) AS waiting "
                 "WHERE held > $1 OR place > $2 OR of_account > $3 LIMIT $4",
                 {std::to_string(kMostWaitingOfGame), std::to_string(kMostFilesWaiting), std::to_string(kMostFilesOfAccount)}, "0", until);
    }

    // Remove the bytes that are due and shrink the store now and then
    void sweep(Database &database, std::chrono::seconds keep_deleted)
    {
        static int sweeps = 0;

        tsunagi::Loop &loop = thread_loop();
        auto until = std::chrono::steady_clock::now() + kSweepFor;
        std::string keep = std::to_string(keep_deleted.count());

        refuse_waiting(database);
        learn_sizes(database);
        take_all(database, loop, "SELECT object, bytes FROM storage_trash WHERE due_at <= now() - $1 * interval '1 second' ORDER BY due_at LIMIT $2", {keep}, keep, until);

        // Room for new files comes before old bytes: the biggest go until there would be enough, the store gives the room back when it is compacted
        int64_t missing = missing_space();
        int64_t made = missing > 0 ? take_all(database, loop, "SELECT object, bytes FROM storage_trash WHERE due_at <= now() ORDER BY bytes DESC NULLS LAST LIMIT $1", {}, "0", until, missing) : 0;

        if (++sweeps % kShareEvery == 0 && keep_deleted.count() > 0)
        {
            keep_to_share(database, loop, until);
        }

        if (made == 0 && sweeps % (missing > 0 ? kCompactInNeed : kCompactEvery) != 0)
        {
            return;
        }

        auto compacted = wait_for<kura::CompactResult>(loop, [&](kura::Callback<kura::CompactResult> done) { ansekai::storage::store().compact(loop, kCompactBelow, std::move(done)); });

        if (!compacted && compacted.error() != kura::Error::Busy)
        {
            std::cerr << "file compaction failed: " << kura::describe(compacted.error()) << std::endl;
        }
    }

    // Compares the store with the database a page at a time. A backup of one of them that was put back is from another moment than the other:
    // bytes no row names go to the trash, and files whose bytes are gone are told to the admins
    class Look
    {
    public:
        // One page, true when the look is over
        bool step(Database &database, std::chrono::seconds keep_deleted)
        {
            if (!objects_done_)
            {
                objects(database, keep_deleted);
                return false;
            }

            if (!files_done_)
            {
                files_done_ = rows(database, "SELECT id::text, object, id::text FROM storage_files WHERE id > $1 ORDER BY id LIMIT $2", file_after_, "file ");
                return false;
            }

            if (!rows(database, "SELECT DISTINCT game_id || '/' || hash AS name, 'worlds/' || game_id || '/' || hash, game_id::text FROM world_versions "
                                "WHERE (game_id, hash) > (split_part($1, '/', 1)::uuid, split_part($1, '/', 2)) ORDER BY 1 LIMIT $2",
                      world_after_, "a world of the game "))
            {
                return false;
            }

            tell();

            return true;
        }

    private:
        void objects(Database &database, std::chrono::seconds keep_deleted)
        {
            auto page = ansekai::storage::store().list(ansekai::storage::kBucket, "", after_, kLookPage);

            if (!page)
            {
                throw std::runtime_error(std::string("the objects can't be listed: ") + kura::describe(page.error()));
            }

            std::string names;

            for (const kura::ObjectInfo &object : page->objects)
            {
                // The names are made here of letters, digits and dashes, one that isn't was never ours
                if (std::ranges::all_of(object.key, [](unsigned char letter) { return std::isalnum(letter) != 0 || letter == '-' || letter == '/'; }))
                {
                    names += (names.empty() ? "" : ",") + object.key;
                }
            }

            // Three times as long as deleted bytes in all, time to notice that the wrong backup was put back
            unnamed_ += static_cast<int64_t>(database.query("INSERT INTO storage_trash (object, due_at) SELECT o, now() + $2 * interval '1 second' FROM unnest($1::text[]) AS o WHERE NOT " +
                                                                kNamed + " ON CONFLICT (object) DO NOTHING RETURNING object",
                                                            {"{" + names + "}", std::to_string(2 * keep_deleted.count())})
                                                 .size());
            after_ = page->next.value_or("");
            objects_done_ = !page->next;
        }

        // The rows after a name, true at the end
        bool rows(Database &database, const std::string &query, std::string &after, const std::string &what)
        {
            auto found = database.query(query, {after, std::to_string(kLookPage)});

            for (const Row &row : found)
            {
                after = *row[0];

                // Gone with its row a moment ago isn't lost
                if (!ansekai::storage::object_size(*row[1]) && !database.query("SELECT 1 FROM (SELECT $1::text AS o) one WHERE " + kNamed, {*row[1]}).empty() && lost_++ == 0)
                {
                    first_lost_ = what + *row[2];
                }
            }

            return found.size() < kLookPage;
        }

        void tell()
        {
            static int64_t told = 0;

            if (unnamed_ > 0)
            {
                std::cerr << "the store holds " << unnamed_ << " objects no row names, they go to the trash" << std::endl;
            }

            if (lost_ > 0)
            {
                std::cerr << "the bytes of " << lost_ << " files are not in the store, the first is " << first_lost_ << std::endl;
            }

            // The same loss is told once
            if (lost_ > told)
            {
                ansekai::site::alerts::tell("Files without their bytes", std::format("The database names {} files whose bytes are not on the disk, the first is {}. "
                                                                                    "A backup of the database that is newer than the copy of the files does this", lost_, first_lost_));
            }

            told = lost_;
        }

        bool objects_done_ = false;
        bool files_done_ = false;
        std::string after_;
        std::string file_after_ = "00000000-0000-0000-0000-000000000000";
        std::string world_after_ = "00000000-0000-0000-0000-000000000000/";
        int64_t unnamed_ = 0;
        int64_t lost_ = 0;
        std::string first_lost_;
    };
} // namespace

/**
 * Keep the store small and in step with the database
 */
void ansekai::storage::run(std::stop_token stop, std::chrono::seconds keep_deleted, std::chrono::seconds check_every)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    std::optional<Look> look;
    auto next_look = std::chrono::steady_clock::now() + std::min<std::chrono::seconds>(check_every, kFirstLook);

    while (!wake.wait_for(lock, stop, kSweepPeriod, [] { return false; }) && !stop.stop_requested())
    {
        try
        {
            auto &database = ansekai::db::thread_connection();

            sweep(database, keep_deleted);

            if (!look && std::chrono::steady_clock::now() >= next_look)
            {
                look.emplace();
            }

            if (look && look->step(database, keep_deleted))
            {
                look.reset();
                next_look = std::chrono::steady_clock::now() + check_every;
            }
        }
        catch (const std::exception &error)
        {
            std::cerr << "looking after the files failed: " << error.what() << std::endl;

            // Half a look says nothing, it starts again with the next one
            if (look)
            {
                look.reset();
                next_look = std::chrono::steady_clock::now() + std::min<std::chrono::seconds>(check_every, kFirstLook);
            }
        }
    }
}

/**
 * Get a file as the SDK sees it
 */
json ansekai::storage::file_json(const File &file)
{
    return {{"id", file.id},
            {"name", file.name},
            {"contentType", file.content_type},
            {"size", file.size},
            {"etag", file.etag},
            {"access", file.access},
            {"folder", file.folder},
            {"ownerId", file.owner_id.empty() ? json(nullptr) : json(file.owner_id)},
            {"createdAt", file.created_at},
            {"updatedAt", file.updated_at}};
}

/**
 * Get a folder as the SDK sees it
 */
json ansekai::storage::folder_json(const Folder &folder)
{
    return {{"name", folder.name}, {"path", folder.path}, {"files", folder.files}, {"bytes", folder.bytes}};
}
