#pragma once

#include "ansekai/core/config.hpp"
#include "ansekai/db/database.hpp"
#include "ansekai/http/request.hpp"

#include <nlohmann/json.hpp>

#include <stop_token>
#include <string>

// Mails to the accounts of the panel and to people who asked for one
// A mail waits in the database and a thread sends it, a request never waits for the mail server and a restart loses nothing
namespace ansekai::mail
{
    // What mails can go out, each one has a subject and a text in every language of the site
    namespace templates
    {
        inline constexpr const char *kWelcome = "welcome";                   // An account was made
        inline constexpr const char *kSignedIn = "signed_in";                // Someone signed in to the account
        inline constexpr const char *kSignInCode = "sign_in_code";           // The code that finishes a sign in
        inline constexpr const char *kSignUpCode = "sign_up_code";           // The code that shows the email of a sign up is real
        inline constexpr const char *kResetCode = "reset_code";              // The code for a new password
        inline constexpr const char *kEmailCode = "email_code";              // The code that shows a new email of an account is real
        inline constexpr const char *kAdminCode = "admin_code";              // The code that opens the admin side or lets one critical action through
        inline constexpr const char *kAdminDone = "admin_done";              // A critical action was done, to every admin
        inline constexpr const char *kPasswordChanged = "password_changed";  // A new password was set with a code
        inline constexpr const char *kEmailChanged = "email_changed";        // The account moved to another email, to the old address
        inline constexpr const char *kAccountExists = "account_exists";      // A sign up or a move to an email that has an account, in place of its code
        inline constexpr const char *kPreRegistered = "pre_registered";      // A pre-registration came in
        inline constexpr const char *kPreApproved = "pre_approved";          // The admin let it in
        inline constexpr const char *kPreRejected = "pre_rejected";          // The admin turned it away
        inline constexpr const char *kGameCreated = "game_created";
        inline constexpr const char *kGameDeleted = "game_deleted";
        inline constexpr const char *kSecurityChanged = "security_changed";  // How players of a game sign in or keep their tokens
        inline constexpr const char *kPlanChanged = "plan_changed";
        inline constexpr const char *kJamEnding = "jam_ending";              // What a game jam gave an account ends in some days
        inline constexpr const char *kJamGift = "jam_gift";                  // The admin gave the people of a game jam a plan or balance
        inline constexpr const char *kPlanRequested = "plan_requested";      // An account asked for a plan, to the admins
        inline constexpr const char *kPlanRequestRejected = "plan_request_rejected"; // The admin turned the request away
        inline constexpr const char *kPaymentsChanged = "payments_changed";
        inline constexpr const char *kOverageLimit = "overage_limit";
        inline constexpr const char *kAlert = "alert"; // A problem of the servers, to the admins // A game or the account used what its overage limit allows // The admin moved payments between the sandbox and production
        inline constexpr const char *kAccountHeld = "account_held";
        inline constexpr const char *kAccountReleased = "account_released";
        inline constexpr const char *kTesterInvited = "tester_invited";           // A developer wants to send tests of a game to somebody
        inline constexpr const char *kMailLimitRequested = "mail_limit_requested"; // An account asked for more mails a day, to the admins
        inline constexpr const char *kMailLimitDecided = "mail_limit_decided";     // It got them, or not
        inline constexpr const char *kReadyMailStopped = "ready_mail_stopped";     // Mails from an address of ours wait, and why
        inline constexpr const char *kNotice = "notice"; // An event of the account the developer asked to hear of, like a balance that runs low
    } // namespace templates

    // Remember the mail server, no mail goes out while its host is empty
    void configure(const core::Config &config);

    // Is a mail server set
    bool enabled();

    // Put a mail in line for an address, the values fill the template
    void send(db::Database &database, const std::string &to, const char *template_name, const nlohmann::json &values = nlohmann::json::object());

    // The same for an account by its id, an account without an email gets none
    void send_to_user(db::Database &database, const std::string &user_id, const char *template_name, const nlohmann::json &values = nlohmann::json::object());

    // The address of the visitor of a request, the frontend tells it in a header that only it can set
    std::string client_address(const http::Request &request);

    // Send what waits on the current thread until the stop, a mail that fails is tried again later and given up after a day
    void run(std::stop_token stop);
} // namespace ansekai::mail
