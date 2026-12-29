#pragma once

#include "ansekai/core/config.hpp"

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

// Amazon SES, which sends the mails of the addresses of ours. Only the main has a key for it and only the main asks: every function here is one or more calls to
// Amazon and nothing else, what they mean for a mail or a developer is decided in post.cpp
namespace ansekai::game_mail::ses
{
    // Read the settings. On a node they count for nothing, whatever stands there
    void configure(const core::Config &config);

    // Is everything there that a mail needs: a key, the domain, the configuration set and the queue of what became of the mails
    bool configured();

    // Do the tests answer for Amazon, they don't wait minutes for the next look
    bool faked();

    // The domain of our addresses, like ansekai.games, and where Amazon sends them from
    const std::string &domain();
    const std::string &region();

    // The settings as one text, a check of others says nothing about these
    std::string fingerprint();

    enum class Result
    {
        Sent,
        Busy,    // Too many in this second
        Crowded, // Too many wait at Amazon for other mail servers
        Full,    // It takes no more from us today
        Tenant,  // It doesn't know the tenant, or not with everything it needs
        Refused, // It took none of it. Why is seen from the state of the tenant and of our account, the names of the errors don't say it
        Away,    // Nobody answered, and nobody has the mail
        Unsure   // It has the whole mail and never said yes
    };

    struct Answer
    {
        Result result = Result::Away;
        std::string message_id; // Of a mail that was sent
        std::string words;      // What Amazon said, for the log of this server and the admin
    };

    struct Mail
    {
        std::string id; // Of our row, what becomes of the mail comes back with it
        std::string from;
        std::string to;
        std::string message; // The whole mail
        std::string tenant;
        std::string game;
        std::string kind;
    };

    // Hand one mail over
    Answer send(const Mail &mail);

    // Every function below but events and done, which have a thread of their own, is asked by one thread that leaves a second between two calls: Amazon takes no more than one a second of everything but mails

    // One step of making a tenant with what it needs, there are three. An empty text went well, one that is there already did too
    std::string make_tenant(const std::string &tenant, int step, std::string &arn);

    struct Tenant
    {
        std::string status; // ENABLED, REINSTATED or DISABLED
        std::string arn;
    };

    std::optional<Tenant> tenant(const std::string &name, std::string &words);

    // How our account stands
    struct Account
    {
        double most_a_day = 0; // Below 0 is no limit
        double most_a_second = 0;
        double sent = 0;       // In the last 24 hours
        bool healthy = false;  // Amazon reviews or stopped nothing
        bool sends = false;    // Out of the sandbox, and not turned off
        std::string standing;  // Its own word, like HEALTHY or PROBATION
    };

    // Empty when Amazon doesn't answer or refuses the question, the words say why
    std::optional<Account> account(std::string &words);

    // Is the domain verified, with its keys and its own address for bounces. Empty is yes, else what is missing
    std::optional<std::string> domain_trouble(); // Nothing when Amazon didn't answer

    // What became of a mail later
    struct Event
    {
        enum class Kind
        {
            Bounce,    // Its mail server refused it for good
            Complaint, // Somebody said that it is spam
            Other
        };

        Kind kind = Kind::Other;
        std::string mail;    // The id of our row
        bool gone = false;   // There is no such mailbox, a server that only didn't like this mail says something else
        std::string receipt; // To take it out of the queue
    };

    // Wait up to 20 seconds for events, there may be none. False in ok when the queue doesn't answer. A stop ends the waiting
    std::vector<Event> events(bool &ok, const std::stop_token &stop);

    // Take an event out of the queue, it comes again otherwise
    void done(const Event &event);
} // namespace ansekai::game_mail::ses
