#include "ansekai/game_mail/ses.hpp"

#include "ansekai/core/json.hpp"
#include "ansekai/http/collect.hpp"
#include "ansekai/site/aws.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <iostream>
#include <memory>
#include <string_view>

/**
 * Usings
 */
using ansekai::game_mail::ses::Account;
using ansekai::game_mail::ses::Answer;
using ansekai::game_mail::ses::Event;
using ansekai::game_mail::ses::Result;
using ansekai::site::aws::Call;
using json = nlohmann::json;

/**
 * Constants
 */
constexpr long kConnectSeconds = 2;
constexpr long kSeconds = 5;       // Of a mail, whoever waits for the main waits longer
constexpr long kMakeSeconds = 20;  // Of a tenant, Amazon takes its time to make one and nobody stands there and waits
constexpr long kPollSeconds = 20;  // The longest a queue holds an answer back
constexpr int kEventsAtOnce = 10;
constexpr std::size_t kMaxAnswer = 4 * 1024 * 1024;
constexpr std::size_t kMaxWords = 300;

namespace
{
    struct Settings
    {
        ansekai::site::aws::Key key;
        std::string region;
        std::string domain;
        std::string set;
        std::string queue; // Its whole address
        std::string fake;  // The tests answer for Amazon
    } settings;

    struct Fetched
    {
        long status = 0; // Nobody answered
        bool sent = false; // The other side may have read the whole call
        std::string error; // The name of what went wrong, SES tells it in a header alone
        std::string body;
    };

    int end_early(void *stop, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
    {
        return static_cast<const std::stop_token *>(stop)->stop_requested() ? 1 : 0;
    }

    Fetched ask(const std::string &method, const Call &call, long seconds, const std::stop_token &stop = {})
    {
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        curl_slist *lines = curl_slist_append(nullptr, "User-Agent: Ansekai");

        for (const std::string &line : ansekai::site::aws::signed_headers(settings.key, call, std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()), method))
        {
            lines = curl_slist_append(lines, line.c_str());
        }

        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(lines, curl_slist_free_all);
        ansekai::http::Collected collected{.body = {}, .limit = kMaxAnswer};
        std::string url = (settings.fake.empty() ? "https://" + call.host : settings.fake) + call.path;
        Fetched fetched;

        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, kConnectSeconds);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, seconds);
        curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, settings.fake.empty() ? "https" : "http");
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, ansekai::http::collect);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &collected);

        curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, end_early);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &stop);

        if (method == "POST")
        {
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, call.body.c_str());
            curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(call.body.size()));
        }

        CURLcode code = curl_easy_perform(curl.get());
        curl_off_t given = 0;

        curl_easy_getinfo(curl.get(), CURLINFO_SIZE_UPLOAD_T, &given);
        fetched.sent = given >= static_cast<curl_off_t>(call.body.size()) && given > 0;

        if (code == CURLE_OK)
        {
            curl_header *error = nullptr;

            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &fetched.status);
            fetched.body = std::move(collected.body);
            fetched.error = curl_easy_header(curl.get(), "x-amzn-errortype", 0, CURLH_HEADER, -1, &error) == CURLHE_OK ? error->value : "";
        }

        return fetched;
    }

    Call mail_call(const std::string &path, const json &body)
    {
        return {.service = "ses", .region = settings.region, .host = "email." + settings.region + ".amazonaws.com", .path = path, .type = "application/json", .target = "",
                .body = body.is_null() ? "" : body.dump()};
    }

    Call queue_call(const char *action, const json &body)
    {
        auto host = settings.queue.find("://");
        std::string rest = host == std::string::npos ? "" : settings.queue.substr(host + 3);

        return {.service = "sqs", .region = settings.region, .host = rest.substr(0, rest.find('/')), .path = "/", .type = "application/x-amz-json-1.0", .target = std::string("AmazonSQS.") + action,
                .body = body.dump()};
    }

    std::string text_in(const json &body, const char *name)
    {
        auto field = body.is_object() ? body.find(name) : body.end();

        return body.is_object() && field != body.end() && field->is_string() ? field->get<std::string>() : "";
    }

    // The name of an error stands in a header (SES) or in the body (SQS), with more behind a colon or in front of a sign. The words are for people
    struct Trouble
    {
        std::string name;
        std::string words;
    };

    Trouble trouble_in(const Fetched &fetched)
    {
        json body = ansekai::core::parse_json(fetched.body);
        std::string name = !fetched.error.empty() ? fetched.error : text_in(body, "__type").empty() ? text_in(body, "code") : text_in(body, "__type");
        std::string words = text_in(body, "message").empty() ? text_in(body, "Message") : text_in(body, "message");

        name = name.substr(name.find('#') == std::string::npos ? 0 : name.find('#') + 1);

        return {name.substr(0, name.find(':')), (fetched.status == 0 ? "no answer" : std::to_string(fetched.status) + (name.empty() ? "" : " " + name) + (words.empty() ? "" : ": " + words)).substr(0, kMaxWords)};
    }

    bool says(std::string text, std::string_view word)
    {
        std::ranges::transform(text, text.begin(), [](unsigned char sign) { return static_cast<char>(std::tolower(sign)); });

        return text.contains(word);
    }

    std::string base64(const std::string &bytes)
    {
        std::string text(4 * ((bytes.size() + 2) / 3), '\0');
        int written = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(text.data()), reinterpret_cast<const unsigned char *>(bytes.data()), static_cast<int>(bytes.size()));

        text.resize(static_cast<std::size_t>(written));

        return text;
    }

    // What Amazon means for a mail. The name of an error comes first, then its words, and the number only says whether the mail may be gone all the same
    Answer meaning(const Fetched &fetched)
    {
        if (fetched.status == 200)
        {
            // It took the mail, whatever else it said
            return {Result::Sent, text_in(ansekai::core::parse_json(fetched.body), "MessageId"), ""};
        }

        auto [name, words] = trouble_in(fetched);

        if (fetched.status == 0)
        {
            return {fetched.sent ? Result::Unsure : Result::Away, "", words};
        }

        if (fetched.status == 429 || says(name, "toomany") || says(name, "throttl") || says(name, "limitexceeded"))
        {
            return {says(words, "daily") ? Result::Full : says(words, "in-flight") ? Result::Crowded : Result::Busy, "", words};
        }

        // Its own servers had trouble, the mail may have been taken before that
        if (fetched.status >= 500)
        {
            return {Result::Unsure, "", words};
        }

        return {says(words, "tenant") || says(words, "associat") ? Result::Tenant : Result::Refused, "", words};
    }

    // The numbers of a mail server that has no such mailbox. Others are about the mail or about the server
    bool no_mailbox(const json &bounce)
    {
        std::string sort = text_in(bounce, "bounceSubType");

        if (sort == "NoEmail" || sort == "Suppressed")
        {
            return true;
        }

        constexpr std::array<std::string_view, 6> kGone{"5.1.1", "5.1.2", "5.1.3", "5.1.6", "5.1.10", "5.2.1"};
        auto people = bounce.is_object() ? bounce.find("bouncedRecipients") : bounce.end();

        return bounce.is_object() && people != bounce.end() && people->is_array() &&
               std::ranges::any_of(*people, [&kGone](const json &person) { return std::ranges::contains(kGone, std::string_view(text_in(person, "status"))); });
    }

    // Of a tenant: arn:aws:ses:eu-central-1:123456789012:tenant/name/id
    std::string arn_of(const std::string &tenant_arn, const std::string &what)
    {
        auto end = tenant_arn.find(":tenant/");

        return end == std::string::npos ? "" : tenant_arn.substr(0, end + 1) + what;
    }
} // namespace

/**
 * Read the settings
 */
void ansekai::game_mail::ses::configure(const core::Config &config)
{
    settings = {.key = {config.ses_key_id, config.ses_secret}, .region = config.ses_region, .domain = config.ses_domain, .set = config.ses_set, .queue = config.ses_queue, .fake = config.ses_url};
}

/**
 * Is everything there
 */
bool ansekai::game_mail::ses::configured()
{
    return !settings.key.id.empty() && !settings.key.secret.empty() && !settings.region.empty() && !settings.domain.empty() && !settings.set.empty() && settings.queue.starts_with("https://");
}

/**
 * Do the tests answer
 */
bool ansekai::game_mail::ses::faked()
{
    return !settings.fake.empty();
}

/**
 * The settings as one text
 */
std::string ansekai::game_mail::ses::fingerprint()
{
    return settings.region + " " + settings.domain + " " + settings.set + " " + settings.queue + " " + settings.key.id;
}

/**
 * The domain of our addresses
 */
const std::string &ansekai::game_mail::ses::domain()
{
    return settings.domain;
}

/**
 * Where Amazon sends them from
 */
const std::string &ansekai::game_mail::ses::region()
{
    return settings.region;
}

/**
 * Hand one mail over
 */
Answer ansekai::game_mail::ses::send(const Mail &mail)
{
    json body = {{"FromEmailAddress", mail.from},
                 {"Destination", {{"ToAddresses", {mail.to}}}},
                 {"Content", {{"Raw", {{"Data", base64(mail.message)}}}}},
                 {"ConfigurationSetName", settings.set},
                 {"TenantName", mail.tenant},
                 {"EmailTags", {{{"Name", "game"}, {"Value", mail.game}}, {{"Name", "kind"}, {"Value", mail.kind}}, {{"Name", "mail"}, {"Value", mail.id}}}}};

    return meaning(ask("POST", mail_call("/v2/email/outbound-emails", body), kSeconds));
}

/**
 * Make a tenant, one step of it
 */
std::string ansekai::game_mail::ses::make_tenant(const std::string &tenant, int step, std::string &arn)
{
    if (step > 0 && arn.empty())
    {
        return "no address of the tenant";
    }

    std::string wanted = step == 1 ? arn_of(arn, "identity/" + settings.domain) : step == 2 ? arn_of(arn, "configuration-set/" + settings.set) : "";
    Fetched fetched = step == 0 ? ask("POST", mail_call("/v2/email/tenants", {{"TenantName", tenant}}), kMakeSeconds)
                                : ask("POST", mail_call("/v2/email/tenants/resources", {{"TenantName", tenant}, {"ResourceArn", wanted}}), kMakeSeconds);

    if (fetched.status == 200)
    {
        arn = step == 0 ? text_in(ansekai::core::parse_json(fetched.body), "TenantArn") : arn;
        return "";
    }

    auto [name, words] = trouble_in(fetched);

    // Made before, maybe only halfway
    if (!says(name, "alreadyexists"))
    {
        return words;
    }

    if (step == 0)
    {
        auto found = ansekai::game_mail::ses::tenant(tenant, words);

        arn = found ? found->arn : "";
        return found ? "" : words;
    }

    return "";
}

/**
 * How a tenant stands
 */
std::optional<ansekai::game_mail::ses::Tenant> ansekai::game_mail::ses::tenant(const std::string &name, std::string &words)
{
    Fetched fetched = ask("POST", mail_call("/v2/email/tenants/get", {{"TenantName", name}}), kSeconds);
    json body = ansekai::core::parse_json(fetched.body);

    if (fetched.status != 200 || !body.is_object() || !body.contains("Tenant"))
    {
        words = trouble_in(fetched).words;
        return std::nullopt;
    }

    return Tenant{text_in(body["Tenant"], "SendingStatus"), text_in(body["Tenant"], "TenantArn")};
}

/**
 * Is the domain in order
 */
std::optional<std::string> ansekai::game_mail::ses::domain_trouble()
{
    Fetched fetched = ask("GET", mail_call("/v2/email/identities/" + settings.domain, nullptr), kSeconds);
    json body = ansekai::core::parse_json(fetched.body);

    if (fetched.status != 200 || !body.is_object())
    {
        std::cerr << "Amazon doesn't tell how the domain stands: " << trouble_in(fetched).words << std::endl;
        return std::nullopt;
    }

    auto part = [&body](const char *name) { return body.contains(name) ? body[name] : json(nullptr); };
    bool verified = part("VerifiedForSendingStatus") == json(true);

    return !verified                                                                             ? settings.domain + " isn't verified"
           : text_in(part("DkimAttributes"), "Status") != "SUCCESS"                              ? "the keys of " + settings.domain + " (DKIM) aren't found"
           : text_in(part("MailFromAttributes"), "MailFromDomainStatus") != "SUCCESS" ? "the address for bounces (MAIL FROM) of " + settings.domain + " isn't found"
                                                                                                 : "";
}

/**
 * How our account stands
 */
std::optional<Account> ansekai::game_mail::ses::account(std::string &words)
{
    Fetched fetched = ask("GET", mail_call("/v2/email/account", nullptr), kSeconds);
    json body = ansekai::core::parse_json(fetched.body);

    if (fetched.status != 200 || !body.is_object() || !body.contains("SendQuota") || !body["SendQuota"].is_object())
    {
        words = trouble_in(fetched).words;
        return std::nullopt;
    }

    const json &quota = body["SendQuota"];
    auto number = [&quota](const char *name) { return quota.contains(name) && quota[name].is_number() ? quota[name].get<double>() : 0.0; };
    auto yes = [&body](const char *name) { return body.contains(name) && body[name].is_boolean() && body[name].get<bool>(); };
    std::string standing = text_in(body, "EnforcementStatus");

    return Account{.most_a_day = number("Max24HourSend"), .most_a_second = number("MaxSendRate"), .sent = number("SentLast24Hours"), .healthy = standing == "HEALTHY",
                   .sends = yes("ProductionAccessEnabled") && yes("SendingEnabled"), .standing = standing};
}

/**
 * Wait for events
 */
std::vector<Event> ansekai::game_mail::ses::events(bool &ok, const std::stop_token &stop)
{
    Fetched fetched = ask("POST", queue_call("ReceiveMessage", {{"QueueUrl", settings.queue}, {"MaxNumberOfMessages", kEventsAtOnce}, {"WaitTimeSeconds", settings.fake.empty() ? kPollSeconds : 1}}),
                          kPollSeconds + kSeconds, stop);
    json body = ansekai::core::parse_json(fetched.body);
    std::vector<Event> found;

    ok = fetched.status == 200;

    if (!ok || !body.is_object() || !body.contains("Messages") || !body["Messages"].is_array())
    {
        return found;
    }

    for (const json &message : body["Messages"])
    {
        Event event;

        event.receipt = text_in(message, "ReceiptHandle");

        json told = ansekai::core::parse_json(text_in(message, "Body"));

        // A topic that wraps what it carries has the event as a text in it
        if (told.is_object() && !told.contains("eventType") && told.contains("Message") && told["Message"].is_string())
        {
            told = ansekai::core::parse_json(told["Message"].get<std::string>());
        }

        std::string type = text_in(told, "eventType");
        json tags = told.is_object() && told.contains("mail") && told["mail"].is_object() && told["mail"].contains("tags") ? told["mail"]["tags"] : json(nullptr);

        // The first line of a topic is a text that says nothing, it has no kind and goes like everything we don't know
        event.mail = tags.is_object() && tags.contains("mail") && tags["mail"].is_array() && !tags["mail"].empty() && tags["mail"][0].is_string() ? tags["mail"][0].get<std::string>() : "";

        if (type == "Bounce" && told.contains("bounce") && text_in(told["bounce"], "bounceType") == "Permanent")
        {
            event.kind = Event::Kind::Bounce;
            event.gone = no_mailbox(told["bounce"]);
        }
        else if (type == "Complaint" && !(told.contains("complaint") && text_in(told["complaint"], "complaintFeedbackType") == "not-spam"))
        {
            event.kind = Event::Kind::Complaint;
        }

        found.push_back(std::move(event));
    }

    return found;
}

/**
 * Take an event out of the queue
 */
void ansekai::game_mail::ses::done(const Event &event)
{
    ask("POST", queue_call("DeleteMessage", {{"QueueUrl", settings.queue}, {"ReceiptHandle", event.receipt}}), kSeconds);
}
