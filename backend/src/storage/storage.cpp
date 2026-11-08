#include "anteiku/storage/storage.hpp"

#include "anteiku/auth/crypto.hpp"
#include "anteiku/auth/plans.hpp"
#include "anteiku/players/players.hpp"

#include "kagune/kagune.hpp"
#include "kakuhou/kakuhou.hpp"

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <format>
#include <functional>
#include <iostream>
#include <stdexcept>

/**
 * Usings
 */
using anteiku::db::Database;
using anteiku::db::Row;
using anteiku::db::Transaction;
using anteiku::db::Value;
using anteiku::storage::Commit;
using anteiku::storage::File;
using anteiku::storage::FilePage;
using anteiku::storage::NewFile;
using anteiku::storage::Settings;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int64_t kMinFileSize = 1000;
constexpr int kMaxFilesPerPlayer = 10000;
constexpr int kSweepBatch = 200;
constexpr int kCompactEvery = 120; // Sweeps, a sweep runs every few seconds
constexpr double kCompactBelow = 0.5; // A segment with less live bytes than this is rewritten
constexpr std::size_t kMaxContentTypeSize = 127;

#define ANTEIKU_FILE_COLUMNS "id, game_id, COALESCE(owner_id::text, ''), name, content_type, size, etag, access, object, " \
                             "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), " \
                             "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"

namespace
{
    std::shared_ptr<kakuhou::Store> opened_store;

    File file_from(const Row &row)
    {
        return {*row[0], *row[1], *row[2], *row[3], *row[4], std::stoll(*row[5]), *row[6], *row[7], *row[8], *row[9], *row[10]};
    }

    // Threads of the pool and the ticker have no loop of their own, Kakuhou needs one to reach the disk
    kagune::Loop &thread_loop()
    {
        thread_local kagune::Loop loop({.entries = 64});

        return loop;
    }

    // Run a call of Kakuhou and wait for its answer on this thread
    template <typename Value>
    std::expected<Value, kakuhou::Error> wait_for(kagune::Loop &loop, const std::function<void(kakuhou::Callback<Value>)> &call)
    {
        std::optional<std::expected<Value, kakuhou::Error>> result;

        call([&result](std::expected<Value, kakuhou::Error> answer) { result.emplace(std::move(answer)); });

        // A post from another loop doesn't keep a loop awake, the timer does
        kagune::Timer keep(loop);

        keep.every(std::chrono::milliseconds(1), [] {});

        while (!result)
        {
            loop.wait();
        }

        return std::move(*result);
    }

    std::string signature_of(Database &database, const File &file, std::string_view expires)
    {
        std::string key = anteiku::players::token_settings(database, file.game_id).keys.secret;
        std::string data = file.id + "." + std::string(expires);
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
void anteiku::storage::open(const std::string &path)
{
    kagune::Loop loop({.entries = 64});

    auto store = wait_for<std::shared_ptr<kakuhou::Store>>(loop, [&path, &loop](kakuhou::Callback<std::shared_ptr<kakuhou::Store>> done)
    {
        kakuhou::Store::open(loop, {.path = path}, std::move(done));
    });

    if (!store)
    {
        throw std::runtime_error(std::string("the file store can't open: ") + kakuhou::describe(store.error()));
    }

    if (!std::ranges::contains((*store)->buckets(), std::string(kBucket)))
    {
        auto made = wait_for<void>(loop, [&store, &loop](kakuhou::DoneCallback done) { (*store)->create_bucket(loop, kBucket, std::move(done)); });

        if (!made)
        {
            throw std::runtime_error(std::string("the file store can't make its bucket: ") + kakuhou::describe(made.error()));
        }
    }

    opened_store = std::move(*store);
}

/**
 * Get the store of the files
 */
kakuhou::Store &anteiku::storage::store()
{
    return *opened_store;
}

/**
 * Is the text a known access name
 */
bool anteiku::storage::known_access(std::string_view access)
{
    return access == "private" || access == "players" || access == "public";
}

/**
 * Is the text a good file name
 */
bool anteiku::storage::valid_name(std::string_view name)
{
    if (name.empty() || name.size() > kMaxNameSize)
    {
        return false;
    }

    // A name goes into headers and into the panel, a control character could break either
    return std::ranges::none_of(name, [](char letter) { return static_cast<unsigned char>(letter) < 0x20 || letter == 0x7f || letter == '"' || letter == '\\'; });
}

/**
 * Is the text a good content type
 */
bool anteiku::storage::valid_content_type(std::string_view type)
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
Settings anteiku::storage::parse_settings(const std::string &text)
{
    Settings settings;
    json value = json::parse(text, nullptr, false);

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

    if (auto field = value.find("maxFilesPerPlayer"); field != value.end() && field->is_number_integer() && field->get<int64_t>() >= 1 && field->get<int64_t>() <= kMaxFilesPerPlayer)
    {
        settings.max_files_per_player = field->get<int>();
    }

    return settings;
}

/**
 * Get the biggest file the game takes
 */
int64_t anteiku::storage::max_file_size(Database &database, const std::string &game_id, const Settings &settings)
{
    auto rows = database.query("SELECT u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {game_id});

    if (rows.empty())
    {
        return 0;
    }

    return std::min(settings.max_file_size, anteiku::auth::find_plan(*rows.front()[0])->max_file_size);
}

/**
 * Get a file
 */
std::optional<File> anteiku::storage::find_file(Database &database, const std::string &id)
{
    auto rows = database.query("SELECT " ANTEIKU_FILE_COLUMNS " FROM storage_files WHERE id = $1", {id});

    if (rows.empty())
    {
        return std::nullopt;
    }

    return file_from(rows.front());
}

/**
 * Get the files of a game from the newest
 */
FilePage anteiku::storage::list_files(Database &database, const std::string &game_id, const std::optional<std::string> &owner_id, const std::string &after, int limit)
{
    // One more row tells if there is a next page
    auto rows = database.query("SELECT " ANTEIKU_FILE_COLUMNS " FROM storage_files f WHERE game_id = $1 AND ($2::uuid IS NULL OR owner_id = $2::uuid) "
                               "AND ($3::uuid IS NULL OR (created_at, id) < (SELECT created_at, id FROM storage_files WHERE id = $3::uuid)) "
                               "ORDER BY created_at DESC, id DESC LIMIT $4",
                               {game_id, owner_id ? Value(*owner_id) : std::nullopt, after.empty() ? std::nullopt : Value(after), std::to_string(limit + 1)});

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
 * Prepare an upload
 */
NewFile anteiku::storage::begin_file(Database &database, NewFile file)
{
    if (file.id.empty())
    {
        file.id = *database.query("SELECT gen_random_uuid()::text").front()[0];
    }

    file.object = file.game_id + "/" + file.id + "/" + anteiku::auth::random_token(8);

    // A day is longer than any upload, the commit takes the row away before that
    database.query("INSERT INTO storage_trash (object, due_at) VALUES ($1, now() + interval '1 day')", {file.object});

    return file;
}

/**
 * Make an upload visible
 */
Commit anteiku::storage::commit_file(Database &database, const NewFile &file, int64_t size, const std::string &etag, const Settings &settings, File &result)
{
    Transaction transaction(database);
    Value owner = file.owner_id.empty() ? std::nullopt : Value(file.owner_id);

    // Locking the player puts its uploads in one line, two of them can't both take the last place
    if (owner && !file.replace)
    {
        database.query("SELECT 1 FROM players WHERE id = $1 FOR UPDATE", {file.owner_id});

        auto count = database.query("SELECT count(*) FROM storage_files WHERE game_id = $1 AND owner_id = $2", {file.game_id, file.owner_id});

        if (std::stoi(*count.front()[0]) >= settings.max_files_per_player)
        {
            return Commit::TooManyFiles;
        }
    }

    anteiku::db::Rows rows;

    if (file.replace)
    {
        rows = database.query("UPDATE storage_files SET name = COALESCE(NULLIF($3, ''), name), content_type = $4, size = $5, etag = $6, object = $7, updated_at = now() "
                              "WHERE id = $1 AND game_id = $2 AND ($8::uuid IS NULL OR owner_id = $8::uuid) RETURNING " ANTEIKU_FILE_COLUMNS,
                              {file.id, file.game_id, file.name, file.content_type, std::to_string(size), etag, file.object, owner});
    }
    else
    {
        rows = database.query("INSERT INTO storage_files (id, game_id, owner_id, name, content_type, size, etag, access, object) "
                              "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9) RETURNING " ANTEIKU_FILE_COLUMNS,
                              {file.id, file.game_id, owner, file.name, file.content_type, std::to_string(size), etag, file.access, file.object});
    }

    if (rows.empty())
    {
        return Commit::NotFound;
    }

    result = file_from(rows.front());

    // The trigger holds the row of the account now, nobody else can move this number
    const auto used = database.query("SELECT u.file_bytes, u.plan FROM games g JOIN users u ON u.id = g.owner_id WHERE g.id = $1", {file.game_id}).front();

    if (std::stoll(*used[0]) > anteiku::auth::find_plan(*used[1])->file_bytes)
    {
        return Commit::StorageFull;
    }

    database.query("DELETE FROM storage_trash WHERE object = $1", {file.object});
    transaction.commit();

    return Commit::Done;
}

/**
 * Change the name or the access of a file
 */
bool anteiku::storage::update_file(Database &database, const std::string &game_id, const std::string &id, const std::optional<std::string> &name,
                                   const std::optional<std::string> &access, File &result)
{
    auto rows = database.query("UPDATE storage_files SET name = COALESCE($3, name), access = COALESCE($4, access), updated_at = now() "
                               "WHERE id = $1 AND game_id = $2 RETURNING " ANTEIKU_FILE_COLUMNS,
                               {id, game_id, name ? Value(*name) : std::nullopt, access ? Value(*access) : std::nullopt});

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
bool anteiku::storage::delete_file(Database &database, const std::string &game_id, const std::string &id)
{
    return !database.query("DELETE FROM storage_files WHERE id = $1 AND game_id = $2 RETURNING id", {id, game_id}).empty();
}

/**
 * Sign a link that reads a file until a time
 */
std::string anteiku::storage::sign_url(Database &database, const File &file, int64_t seconds)
{
    std::string expires = std::to_string(unix_now() + std::clamp<int64_t>(seconds, 1, kMaxUrlSeconds));

    return "/api/storage/file?id=" + file.id + "&expires=" + expires + "&signature=" + signature_of(database, file, expires);
}

/**
 * Check the signature of a link
 */
bool anteiku::storage::signature_valid(Database &database, const File &file, std::string_view expires, std::string_view signature)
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
std::optional<std::string> anteiku::storage::read_bytes(const File &file)
{
    if (file.size > static_cast<int64_t>(kMaxReadSize))
    {
        return std::nullopt;
    }

    kagune::Loop &loop = thread_loop();
    auto reader = store().get(loop, kBucket, file.object);

    if (!reader)
    {
        return std::nullopt;
    }

    std::string bytes(static_cast<std::size_t>(reader->remaining()), '\0');
    std::size_t filled = 0;

    while (filled < bytes.size())
    {
        auto count = wait_for<std::size_t>(loop, [&](kakuhou::Callback<std::size_t> done)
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
 * Remove the bytes that are due and shrink the store now and then
 */
void anteiku::storage::sweep(Database &database)
{
    static int sweeps = 0;

    if (!opened_store)
    {
        return;
    }

    kagune::Loop &loop = thread_loop();

    for (const Row &row : database.query("SELECT object FROM storage_trash WHERE due_at <= now() ORDER BY due_at LIMIT $1", {std::to_string(kSweepBatch)}))
    {
        const std::string &object = *row[0];
        auto removed = wait_for<void>(loop, [&](kakuhou::DoneCallback done) { store().remove(loop, kBucket, object, std::move(done)); });

        // Bytes that never arrived are just as gone
        if (!removed && removed.error() != kakuhou::Error::NotFound)
        {
            std::cerr << "file sweep failed: " << kakuhou::describe(removed.error()) << std::endl;
            break;
        }

        database.query("DELETE FROM storage_trash WHERE object = $1 AND due_at <= now()", {object});
    }

    if (++sweeps % kCompactEvery != 0)
    {
        return;
    }

    auto compacted = wait_for<kakuhou::CompactResult>(loop, [&](kakuhou::Callback<kakuhou::CompactResult> done) { store().compact(loop, kCompactBelow, std::move(done)); });

    if (!compacted && compacted.error() != kakuhou::Error::Busy)
    {
        std::cerr << "file compaction failed: " << kakuhou::describe(compacted.error()) << std::endl;
    }
}

/**
 * Get a file as the SDK sees it
 */
json anteiku::storage::file_json(const File &file)
{
    return {{"id", file.id},
            {"name", file.name},
            {"contentType", file.content_type},
            {"size", file.size},
            {"etag", file.etag},
            {"access", file.access},
            {"ownerId", file.owner_id.empty() ? json(nullptr) : json(file.owner_id)},
            {"createdAt", file.created_at},
            {"updatedAt", file.updated_at}};
}
