#pragma once

#include "ansekai/db/database.hpp"

#include <nlohmann/json_fwd.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace kura
{
    class Store;
} // namespace kura

namespace ansekai::storage
{
    inline constexpr std::string_view kBucket = "files"; // Every game shares it, a key starts with the id of its game
    inline constexpr std::string_view kSiteBucket = "site"; // The files of the landing, apart from the ones of games: no plan and no sweep of theirs counts these
    inline constexpr std::size_t kMaxNameSize = 255;
    inline constexpr std::size_t kMaxFolderSize = 512;
    inline constexpr std::size_t kMaxFolderPart = 100;
    inline constexpr int kMaxFolderDepth = 16;
    inline constexpr std::size_t kMaxReadSize = 1024 * 1024; // What server code can read at once, it holds the bytes in memory
    inline constexpr int64_t kMaxUrlSeconds = 7 * 24 * 60 * 60;
    inline constexpr int64_t kDefaultUrlSeconds = 60 * 60;
    inline constexpr std::chrono::hours kMaxUploadTime(12); // An upload ends within this, its row in the trash waits longer
    inline constexpr std::chrono::minutes kUploadGrace(5);  // After these an upload brought at least kSlowestUpload bytes for every second: the store can't
    inline constexpr uint64_t kSlowestUpload = 16 * 1024;   // take back the space of what was deleted around its bytes before it ends

    // What a module of a game allows, the plan has the last word on sizes
    struct Settings
    {
        bool player_uploads = true;
        int64_t max_file_size = 10 * 1000 * 1000;
        std::string default_access = "private";
        int max_files_per_player = 100;
        std::string file_road = "auto"; // Where the bytes go: auto follows the connection of the module, or http, websocket, webtransport
    };

    struct File
    {
        std::string id;
        std::string game_id;
        std::string owner_id; // Empty for a file of the panel or of server code
        std::string name;
        std::string content_type;
        int64_t size = 0;
        std::string etag;
        std::string access; // private, players or public
        std::string folder; // Like avatars/2026, empty is the root
        std::string object; // Key in Kura, never shown to anyone
        std::string created_at;
        std::string updated_at;
    };

    struct FilePage
    {
        std::vector<File> files;
        std::string next; // Pass as after for the next page, empty at the end
    };

    // A folder right under the one that is open, with what is inside it at any depth
    struct Folder
    {
        std::string name;
        std::string path;
        int64_t files = 0;
        int64_t bytes = 0;
    };

    // What an upload asks to become
    struct NewFile
    {
        std::string id;
        std::string game_id;
        std::string owner_id;
        std::string name;
        std::string content_type;
        std::string access;
        std::string folder;
        std::string object;
        bool replace = false; // The id is already there, its bytes change
    };

    enum class Commit
    {
        Done,
        NotFound,     // A replace of a file that is gone
        StorageFull,  // The files of the plan are full
        TooManyFiles  // The player has as many files as the game allows, or the game as many as its plan
    };

    // Open the store of the files, it runs before the server starts and throws std::runtime_error on failure, also while another program has it open
    void open(const std::string &path);

    // Get the store of the files
    kura::Store &store();

    // Is the disk of the files nearly out of space, a write that failed with an error of the disk did so for this when it is
    bool disk_full();

    // Do the bytes fit on the disk of the files and leave its reserve free: a store whose log can't be written stops taking anything
    bool has_room(uint64_t bytes);

    // The bytes of an upload on its way, held until it ends: they count against the disk and the account before they are written,
    // uploads at once each fit alone and filled the disk together
    struct Reservation
    {
        uint64_t bytes = 0;
        std::string account;

        ~Reservation();
    };

    // Hold room for an upload, empty with disk_full or storage_full when it doesn't fit with the others on their way
    std::shared_ptr<Reservation> reserve(uint64_t bytes, const std::string &account, int64_t account_used, int64_t account_limit, std::string &refusal);

    // Is the text a known access name
    bool known_access(std::string_view access);

    // Is the text a good file name, it is only shown, the id is what finds a file
    bool valid_name(std::string_view name);

    // Clean a folder path, slashes at the ends go away, empty means that it can't be used
    std::optional<std::string> clean_folder(std::string_view folder);

    // Is the text a good content type
    bool valid_content_type(std::string_view type);

    // Read the settings of the module, values out of range fall back to the defaults
    Settings parse_settings(const std::string &settings);

    // Where the bytes of files go: auto takes the connection of storage, which is HTTP, a WebSocket or WebTransport
    bool known_file_road(std::string_view road);
    std::string file_road(const Settings &settings, std::string_view mode);

    // Get the biggest file the game takes, the smaller of its setting and its plan
    int64_t max_file_size(db::Database &database, const std::string &game_id, const Settings &settings);

    // Get a file, empty means that there is no such file
    std::optional<File> find_file(db::Database &database, const std::string &id);

    // Get the files of a game from the newest, an owner limits them to one player and a folder to one folder, without one every folder counts
    FilePage list_files(db::Database &database, const std::string &game_id, const std::optional<std::string> &owner_id, const std::optional<std::string> &folder,
                        const std::string &after, int limit,
                        bool shared_only = false);

    // Get the folders right under a folder, with an owner only the ones that hold files of that player
    // shared_only leaves the private files out: another player sees neither them nor their folders, counts or sizes
    std::vector<Folder> list_folders(db::Database &database, const std::string &game_id, const std::optional<std::string> &owner_id, const std::string &folder,
                                     bool shared_only = false);

    // Make an empty folder, its parents show up by themselves
    bool make_folder(db::Database &database, const std::string &game_id, const std::string &path);

    // Move a folder and everything inside it, false means that the target is inside the folder itself
    bool move_folder(db::Database &database, const std::string &game_id, const std::string &from, const std::string &to);

    // Delete a folder with every file inside it, the result is how many files went
    int64_t delete_folder(db::Database &database, const std::string &game_id, const std::string &path);

    // Prepare an upload, the bytes are garbage until commit_file()
    NewFile begin_file(db::Database &database, NewFile file);

    // Make an upload visible, everything happens in one transaction
    Commit commit_file(db::Database &database, const NewFile &file, int64_t size, const std::string &etag, const Settings &settings, File &result);

    // An upload that didn't become a file, its bytes leave with the next sweep; one that did become a file after all keeps them
    void refuse_file(db::Database &database, const NewFile &file);

    // The same without the database, for a thread that can't wait for it or while it is away: run() does it with its next sweep
    void refuse_later(NewFile file);

    // Change the name, the access or the folder of a file, false means that it isn't there
    bool update_file(db::Database &database, const std::string &game_id, const std::string &id, const std::optional<std::string> &name,
                     const std::optional<std::string> &access, const std::optional<std::string> &folder, File &result);

    // Delete a file, false means that it isn't there. Its bytes stay two days for a backup that still names them, less when the disk gets short
    bool delete_file(db::Database &database, const std::string &game_id, const std::string &id);

    // Sign a link that reads a file until a time, anyone with the link can read it
    std::string sign_url(db::Database &database, const File &file, int64_t seconds);

    // Check the signature of a link
    bool signature_valid(db::Database &database, const File &file, std::string_view expires, std::string_view signature);

    // Read a small file into memory, on any thread, empty means that it failed
    std::optional<std::string> read_bytes(const File &file);

    // Keep bytes that aren't a file of the module under a name of their own, like the file of a world, on any thread
    // A row of storage_trash with the name takes them away like the bytes of a file
    bool put_object(const std::string &object, std::string bytes);

    // Read such bytes back, or a part of them, empty when they are missing, bigger than the limit or the disk failed
    std::optional<std::string> get_object(const std::string &object, uint64_t max_size, std::optional<std::pair<uint64_t, uint64_t>> range = std::nullopt);

    // The size of such bytes, empty when they are missing
    std::optional<uint64_t> object_size(const std::string &object);

    // Removes the bytes nothing needs anymore, shrinks the store now and then and compares the files with the database once a day.
    // It has a thread of its own, a store that is shrunk takes a while
    void run(std::stop_token stop, std::chrono::seconds keep_deleted, std::chrono::seconds check_every);

    // Get a file as the SDK sees it
    nlohmann::json file_json(const File &file);

    // Get a folder as the SDK sees it
    nlohmann::json folder_json(const Folder &folder);
} // namespace ansekai::storage
