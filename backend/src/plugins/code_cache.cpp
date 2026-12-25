#include "ansekai/plugins/code_cache.hpp"

#include "ansekai/core/crashes.hpp"
#include "ansekai/players/players.hpp"
#include "ansekai/plugins/vm.hpp"

#include <utility>

/**
 * Usings
 */
using Bytecode = ansekai::plugins::Bytecode;
using CodeCache = ansekai::plugins::CodeCache;

/**
 * Constants
 */
constexpr std::size_t kServerCode = 128u << 20; // Compiled code of every game together, a version is a few kilobytes and 320 KB at most
constexpr std::size_t kEntryCost = 256;         // What an entry holds next to its code

CodeCache::CodeCache(std::size_t limit) : limit_(limit)
{
}

/**
 * Get the code of a key
 */
Bytecode CodeCache::find(const std::string &key)
{
    std::scoped_lock lock(mutex_);
    auto found = places_.find(key);

    if (found == places_.end())
    {
        return nullptr;
    }

    entries_.splice(entries_.begin(), entries_, found->second);

    return found->second->code;
}

/**
 * Keep code under a key
 */
void CodeCache::keep(const std::string &key, Bytecode code)
{
    std::size_t size = code->size() + key.size() + kEntryCost;
    std::scoped_lock lock(mutex_);

    // Two threads may compile the same code at once, one of them is enough
    if (size > limit_ || places_.contains(key))
    {
        return;
    }

    while (bytes_ + size > limit_)
    {
        const Entry &last = entries_.back();

        bytes_ -= last.code->size() + last.key.size() + kEntryCost;
        places_.erase(last.key);
        entries_.pop_back();
    }

    entries_.push_front({key, std::move(code)});
    places_.emplace(entries_.front().key, entries_.begin());
    bytes_ += size;
}

/**
 * Get the bytes it holds
 */
std::size_t CodeCache::bytes() const
{
    std::scoped_lock lock(mutex_);

    return bytes_;
}

/**
 * The bytecode of a key, compiled when it isn't there
 */
Bytecode ansekai::plugins::compiled(const std::string &key, const std::function<std::optional<std::string>()> &source)
{
    static CodeCache cache(kServerCode);

    if (auto code = cache.find(key))
    {
        return code;
    }

    auto text = source();

    if (!text)
    {
        return nullptr;
    }

    auto made = compile(*text);

    if (!made.error.empty())
    {
        return nullptr;
    }

    auto code = std::make_shared<const std::string>(std::move(made.bytecode));

    cache.keep(key, code);

    return code;
}

/**
 * Compile what the owner of a game sent
 */
ansekai::plugins::Compiled ansekai::plugins::compile_for(ansekai::db::Database &database, const std::string &game_id, const std::string &source)
{
    std::string account = ansekai::players::account_of(database, game_id);

    // The compiler is code of the server that works for the game too
    if (ansekai::core::crashes::resting(game_id, account))
    {
        return {"", ansekai::core::crashes::kRests};
    }

    ansekai::core::crashes::Running running(game_id, account);

    return compile(source);
}
