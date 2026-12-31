#include "ansekai/billing/steps.hpp"

#include "ansekai/billing/money.hpp"

#include <algorithm>
#include <cstdlib>

/**
 * Usings
 */
using ansekai::billing::steps::Kept;
using ansekai::billing::steps::Servers;
using ansekai::billing::steps::Step;
using ansekai::usage::Use;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr int64_t kSameMembership = 1000; // Milliseconds

namespace
{
    // The membership that numbers of this moment are of when nothing but the time tells, 0 for one that is over
    int64_t membership_at(const Servers &servers, const std::string &server, int64_t at)
    {
        auto joined = servers.joined.find(server);

        return joined == servers.joined.end() || (at < joined->second && servers.again.contains(server)) ? 0 : joined->second;
    }

    json with_counted(json counted, const json &more)
    {
        for (const auto &[environment, use] : more.items())
        {
            counted[environment] = ansekai::usage::use_json((counted.contains(environment) ? ansekai::usage::use_from(counted[environment]) : Use{}) + ansekai::usage::use_from(use));
        }

        return counted;
    }

    // Every release before this says 0 there, the main it runs on had no other server beside it that wrote such a row
    bool is_ours(const Kept &unnamed, int64_t joined)
    {
        return unnamed.joined.value_or(0) == 0 || ansekai::billing::steps::same_membership(*unnamed.joined, joined);
    }
} // namespace

/**
 * Until when everything of a server is known
 */
int64_t Servers::known(const std::string &server) const
{
    auto told = until.find(server);
    auto member = joined.find(server);

    return std::max(told == until.end() ? 0 : told->second, member == joined.end() ? 0 : member->second);
}

int64_t Servers::told_before(const std::string &server) const
{
    auto told = until.find(server);
    auto member = joined.find(server);

    return told == until.end() || (member != joined.end() && told->second > member->second) ? 0 : told->second;
}

bool Servers::counts(const std::string &server) const
{
    return !counting || server == here || counting->contains(server);
}

/**
 * The memberships
 */
bool ansekai::billing::steps::same_membership(int64_t one, int64_t other)
{
    return one == other || (one != 0 && other != 0 && std::abs(one - other) < kSameMembership);
}

int64_t ansekai::billing::steps::membership_of(const Servers &servers, const std::string &server, const usage::Told &told)
{
    switch (told.life)
    {
    case ansekai::usage::Life::Present:
        return told.joined;
    case ansekai::usage::Life::Ended:
        return 0;
    case ansekai::usage::Life::Unknown:
        break;
    }

    return membership_at(servers, server, told.at);
}

int64_t ansekai::billing::steps::membership_of(const Servers &servers, const std::string &server, const Kept &kept)
{
    return kept.joined.value_or(membership_at(servers, server, kept.seen_at));
}

/**
 * What is new
 */
Step ansekai::billing::steps::step_of(const Servers &servers, const std::string &server, const std::optional<Kept> &kept, const usage::Told &told)
{
    int64_t membership = membership_of(servers, server, told);

    // The main reads its own numbers in its own database, they never begin again
    bool begins = kept && server != servers.here && membership != 0 && !same_membership(membership, membership_of(servers, server, *kept));

    // A server the admin forgot may still run and write under its name: once the one of now was counted that says nothing anymore, and neither does a row
    // that nobody signed from before it
    auto present = servers.joined.find(server);
    bool over = membership == 0 && present != servers.joined.end();
    bool stale = over && (told.life == ansekai::usage::Life::Unknown || (kept && same_membership(membership_of(servers, server, *kept), present->second)));

    return {told.use.above(kept && !begins ? kept->seen : Use{}), begins, stale || (kept && !begins && told.at <= kept->seen_at)};
}

/**
 * Does it have a price
 */
bool ansekai::billing::steps::has_price(const Paid &paid, const Servers &servers, const std::string &server, int64_t since)
{
    return paid.started && servers.counts(server) && ansekai::billing::money::counts_since(*paid.started, server == servers.here ? 0 : paid.margin, since);
}

/**
 * What is kept after it
 */
Kept ansekai::billing::steps::count(const Servers &servers, const std::string &server, const std::optional<Kept> &before, const usage::Told &told, int64_t month_start, const Paid &paid)
{
    Step step = step_of(servers, server, before, told);
    int64_t membership = membership_of(servers, server, told);
    Kept kept = before.value_or(Kept{.seen = {}, .seen_at = month_start, .counted = json::object(), .joined = membership});

    // The rest of a membership that is over was used before the one of now began, whatever that one told since
    int64_t since = membership == 0 && servers.joined.contains(server) ? std::max(kept.seen_at, servers.told_before(server))
                                                                       : std::max(step.begins ? month_start : kept.seen_at, servers.known(server));

    // A server that told everything since then had nothing new for this account until it did
    if (step.more.any() && !step.late && has_price(paid, servers, server, since))
    {
        kept.counted = with_counted(std::move(kept.counted), {{paid.environment, ansekai::usage::use_json(step.more)}});
    }

    if (step.begins || (server == servers.here && membership != 0))
    {
        kept.joined = membership;
    }
    else
    {
        kept.joined = membership_of(servers, server, kept);
    }

    kept.seen = step.begins ? told.use : step.late ? kept.seen : kept.seen.most(told.use);
    kept.seen_at = step.begins ? told.at : std::max(kept.seen_at, told.at);

    return kept;
}

/**
 * The row of the main under the empty name
 */
Kept ansekai::billing::steps::unnamed(const Kept &named)
{
    return {named.seen, named.seen_at, json::object(), named.joined};
}

std::optional<Kept> ansekai::billing::steps::fold(const std::optional<Kept> &named, const std::optional<Kept> &unnamed, int64_t joined)
{
    if (!unnamed || !is_ours(*unnamed, joined))
    {
        return named;
    }

    if (!named)
    {
        return Kept{unnamed->seen, unnamed->seen_at, unnamed->counted, joined};
    }

    return Kept{named->seen.most(unnamed->seen), std::max(named->seen_at, unnamed->seen_at), with_counted(named->counted, unnamed->counted), joined};
}

bool ansekai::billing::steps::to_fold(const Kept &unnamed, int64_t joined)
{
    return is_ours(unnamed, joined) && (!unnamed.counted.empty() || unnamed.joined.value_or(0) == 0);
}

/**
 * A new name
 */
Kept ansekai::billing::steps::renamed(const Kept &server, const std::optional<Kept> &before)
{
    Kept kept = server;

    if (before)
    {
        kept.counted = with_counted(std::move(kept.counted), before->counted);
    }

    return kept;
}
