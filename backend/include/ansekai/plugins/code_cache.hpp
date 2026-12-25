#pragma once

#include "ansekai/db/database.hpp"
#include "ansekai/plugins/vm.hpp"

#include <cstddef>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ansekai::plugins
{
    using Bytecode = std::shared_ptr<const std::string>;

    // Compiled code that never changes under its key, like a published version. The one that waited longest goes when all of it
    // together passes the limit; code that runs keeps its own until it ends
    class CodeCache
    {
    public:
        explicit CodeCache(std::size_t limit);

        // Get the code of a key, empty when it isn't here
        Bytecode find(const std::string &key);

        // Keep code under a key
        void keep(const std::string &key, Bytecode code);

        // Get the bytes it holds
        std::size_t bytes() const;

    private:
        struct Entry
        {
            std::string key;
            Bytecode code;
        };

        mutable std::mutex mutex_;
        std::list<Entry> entries_; // The last one used first
        std::unordered_map<std::string_view, std::list<Entry>::iterator> places_;
        std::size_t limit_;
        std::size_t bytes_ = 0;
    };

    // The bytecode of plugins, loops and rooms from the cache of the server, compiled from the source when it isn't there.
    // Empty when there is no source or it doesn't compile
    Bytecode compiled(const std::string &key, const std::function<std::optional<std::string>()> &source);

    // Compile code its owner sent, a compiler that dies with it names the game (core/crashes). Code of a game that rests here isn't compiled
    Compiled compile_for(ansekai::db::Database &database, const std::string &game_id, const std::string &source);
} // namespace ansekai::plugins
