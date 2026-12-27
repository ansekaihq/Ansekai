#include "ansekai/game_mail/smtp.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

/**
 * Usings
 */
using ansekai::game_mail::Connection;
using ansekai::game_mail::Outcome;
using ansekai::game_mail::Stage;
using ansekai::game_mail::Watch;
using Clock = std::chrono::steady_clock;

/**
 * Constants
 */
constexpr std::chrono::seconds kTalk(30);    // From the name of the server to the last byte of the text
constexpr std::chrono::seconds kAnswer(120); // For the answer to the text: servers look for spam first, and one that got no time to say yes gets the mail again
constexpr std::chrono::seconds kGoodbye(3);
constexpr long kConnectSeconds = 20;          // Some servers let a stranger wait a while before they say hello
constexpr std::size_t kMaxHeard = 64 * 1024; // Of answers to one mail

/**
 * Keep a socket
 */
bool Watch::add(int socket, Clock::time_point until) noexcept
{
    std::scoped_lock lock(mutex_);
    auto place = std::ranges::find(places_, -1, &Place::socket);

    if (ended_ || place == places_.end())
    {
        return false;
    }

    *place = {socket, until};

    return true;
}

/**
 * Give a socket another time
 */
void Watch::until(int socket, Clock::time_point until) noexcept
{
    std::scoped_lock lock(mutex_);

    if (auto place = std::ranges::find(places_, socket, &Place::socket); socket >= 0 && place != places_.end() && !ended_)
    {
        place->until = until;
    }
}

/**
 * Close a socket
 */
void Watch::close(int socket) noexcept
{
    // Under the lock: between a close and the end of its place another thread could get the same number, and look() would end the wrong one
    std::scoped_lock lock(mutex_);

    if (auto place = std::ranges::find(places_, socket, &Place::socket); socket >= 0 && place != places_.end())
    {
        place->socket = -1;
    }

    ::close(socket);
}

/**
 * End the sockets whose time is over
 */
void Watch::look(Clock::time_point now) noexcept
{
    std::scoped_lock lock(mutex_);

    for (const Place &place : places_)
    {
        if (place.socket >= 0 && now >= place.until)
        {
            ::shutdown(place.socket, SHUT_RDWR);
        }
    }
}

/**
 * End all sockets
 */
void Watch::end() noexcept
{
    {
        std::scoped_lock lock(mutex_);

        ended_ = true;
    }

    look(Clock::time_point::max());
}

/**
 * Did the end come
 */
bool Watch::ended() noexcept
{
    std::scoped_lock lock(mutex_);

    return ended_;
}

/**
 * Open a socket for curl, the address is the one it connects to
 */
curl_socket_t Connection::open_socket(void *pointer, curlsocktype purpose, curl_sockaddr *address) noexcept
{
    Talk &talk = *static_cast<Talk *>(pointer);

    // Nothing the connection before it heard is true for a new one
    talk.secure = false;
    talk.asked = false;
    talk.logged_in = false;
    talk.stage = Stage::Connect;

    if (purpose != CURLSOCKTYPE_IPCXN || address->family != AF_INET || address->addrlen < sizeof(sockaddr_in))
    {
        talk.blocked = true;
        return CURL_SOCKET_BAD;
    }

    sockaddr_in to{};

    std::memcpy(&to, &address->addr, sizeof(to));

    if (!may_connect(to, talk.connection->server_.host, talk.connection->test_))
    {
        talk.blocked = true;
        return CURL_SOCKET_BAD;
    }

    // One address for one mail: a name with a hundred of them would make this server knock at a hundred doors
    if (talk.opened++ > 0)
    {
        return CURL_SOCKET_BAD;
    }

    int socket = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);

    if (socket < 0)
    {
        return CURL_SOCKET_BAD;
    }

    if (!talk.connection->watch_.add(socket, talk.until))
    {
        ::close(socket);
        return CURL_SOCKET_BAD;
    }

    talk.socket = socket;

    return socket;
}

/**
 * Close a socket for curl
 */
int Connection::close_socket(void *pointer, curl_socket_t socket) noexcept
{
    Talk &talk = *static_cast<Talk *>(pointer);

    // It ended before the server said a word about this mail: it was the connection of the mails before
    if (talk.socket == socket && talk.heard == 0)
    {
        talk.secure = false;
        talk.asked = false;
        talk.logged_in = false;
        talk.stage = Stage::Connect;
    }

    talk.connection->watch_.close(socket);
    talk.socket = talk.socket == socket ? -1 : talk.socket;

    return 0;
}

/**
 * TLS begins on the connection
 */
CURLcode Connection::start_tls(CURL *, void *, void *pointer) noexcept
{
    Talk &talk = *static_cast<Talk *>(pointer);

    // Whoever stands between can have said anything until here
    talk.secure = true;
    talk.asked = false;
    talk.logged_in = false;
    talk.last = 0;
    talk.refused = 0;
    talk.day_is_full = false;

    return CURLE_OK;
}

/**
 * A line of the server
 */
std::size_t Connection::hear(char *line, std::size_t size, std::size_t count, void *pointer) noexcept
{
    Talk &talk = *static_cast<Talk *>(pointer);
    std::size_t bytes = size * count;

    // Less than what came ends the talk. curl reads lines of an answer without a look at its clock, so this is where one without an end stops
    talk.heard += bytes;

    if (talk.heard > kMaxHeard || Clock::now() >= talk.until)
    {
        return 0;
    }

    bool digits = bytes >= 3 && std::all_of(line, line + 3, [](char sign) { return sign >= '0' && sign <= '9'; });

    // The end of an answer has a space behind its number, or nothing at all. curl passes over every other line, so this does too
    if (!digits || bytes < 4 || (line[3] != ' ' && bytes != 5))
    {
        return bytes;
    }

    const int before = talk.last;

    talk.last = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');

    if (talk.last >= 400)
    {
        // The number behind the number, 5.4.5 is a daily limit wherever it comes. 4.4.5 is a server that is busy for a moment
        talk.day_is_full = talk.day_is_full || (bytes >= 9 && line[4] == '5' && line[5] == '.' && line[6] == '4' && line[7] == '.' && line[8] == '5' && (bytes == 9 || line[9] < '0' || line[9] > '9'));
        talk.refused = talk.refused == 0 ? talk.last : talk.refused;
    }
    else if (talk.last == 334 && talk.secure && !talk.logged_in)
    {
        talk.asked = true;
    }
    else if (talk.last == 235 && before == 334 && talk.asked && !talk.logged_in)
    {
        talk.logged_in = true;
        talk.stage = Stage::Sender;
    }
    else if (talk.logged_in && talk.refused == 0)
    {
        talk.stage = talk.stage == Stage::Sender      ? Stage::Recipient
                     : talk.stage == Stage::Recipient ? Stage::Data
                     : talk.stage == Stage::Data      ? Stage::Text
                     : talk.whole                     ? Stage::Sent
                                                      : talk.stage;
    }

    return bytes;
}

/**
 * Give curl the next piece of the mail
 */
std::size_t Connection::give(char *buffer, std::size_t size, std::size_t count, void *pointer) noexcept
{
    Talk &talk = *static_cast<Talk *>(pointer);

    // curl sends without a login when the server offers none. A mail server that takes mail from anybody is no mail account of a customer, and it may be
    // one that trusts this machine for where it stands
    if (!talk.logged_in)
    {
        talk.without_login = true;
        return CURL_READFUNC_ABORT;
    }

    std::size_t bytes = std::min(talk.size - talk.given, size * count);

    std::memcpy(buffer, talk.text + talk.given, bytes);
    talk.given += bytes;

    // curl has the last byte, from here on the mail may have arrived whatever happens
    if (talk.given == talk.size && !talk.whole)
    {
        talk.whole = true;
        talk.until = Clock::now() + kAnswer;
        talk.connection->watch_.until(talk.socket, talk.until);
    }

    return bytes;
}

Connection::Connection(MailServer server, Watch &watch, std::optional<TestServer> test) : server_(std::move(server)), watch_(watch), test_(std::move(test))
{
    curl_.reset(curl_easy_init());

    if (!curl_)
    {
        throw std::runtime_error("no curl handle");
    }

    CURL *curl = curl_.get();
    auto set = [curl](CURLoption option, auto value)
    {
        if (curl_easy_setopt(curl, option, value) != CURLE_OK)
        {
            throw std::runtime_error("curl doesn't take option " + std::to_string(static_cast<int>(option)));
        }
    };

    talk_.connection = this;

    // On 465 TLS starts with the connection, on the others the server has to offer it before anything is said
    std::string url = (server_.port == 465 ? "smtps://" : "smtp://") + server_.host + ":" + std::to_string(server_.port) + "/" + server_.hello;

    set(CURLOPT_URL, url.c_str());
    set(CURLOPT_PROTOCOLS_STR, "smtp,smtps");
    set(CURLOPT_PROXY, ""); // Also the one of the environment
    set(CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
    set(CURLOPT_IPRESOLVE, static_cast<long>(CURL_IPRESOLVE_V4));
    set(CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
    set(CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    set(CURLOPT_SSL_VERIFYPEER, 1L);
    set(CURLOPT_SSL_VERIFYHOST, 2L);
    set(CURLOPT_USERNAME, server_.username.c_str());
    set(CURLOPT_PASSWORD, server_.password.c_str());
    // The server doesn't pick how: the others are old, or make curl ask a name server the server names. The TLS around it keeps the password
    set(CURLOPT_LOGIN_OPTIONS, "AUTH=PLAIN;AUTH=LOGIN");
    set(CURLOPT_UPLOAD, 1L);
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_MAXCONNECTS, 1L);
    set(CURLOPT_CONNECTTIMEOUT, kConnectSeconds);
    set(CURLOPT_TIMEOUT, static_cast<long>((kTalk + kAnswer).count()));
    set(CURLOPT_SERVER_RESPONSE_TIMEOUT, static_cast<long>((kTalk + kAnswer).count())); // curl counts it from the last command, the text is none. The watch has the real limits
    set(CURLOPT_OPENSOCKETFUNCTION, open_socket);
    set(CURLOPT_OPENSOCKETDATA, static_cast<void *>(&talk_));
    set(CURLOPT_CLOSESOCKETFUNCTION, close_socket);
    set(CURLOPT_CLOSESOCKETDATA, static_cast<void *>(&talk_));
    set(CURLOPT_SSL_CTX_FUNCTION, start_tls);
    set(CURLOPT_SSL_CTX_DATA, static_cast<void *>(&talk_));
    set(CURLOPT_HEADERFUNCTION, hear);
    set(CURLOPT_HEADERDATA, static_cast<void *>(&talk_));
    set(CURLOPT_READFUNCTION, give);
    set(CURLOPT_READDATA, static_cast<void *>(&talk_));

    if (test_ && server_.host == test_->host)
    {
        std::string way = server_.host + ":" + std::to_string(server_.port) + ":" + test_->address + ":" + std::to_string(test_->port);

        to_test_.reset(curl_slist_append(nullptr, way.c_str()));
        set(CURLOPT_CONNECT_TO, to_test_.get());
        set(CURLOPT_CAINFO, test_->authority.c_str());
    }
}

Connection::~Connection()
{
    // curl says goodbye and waits for an answer without its clock
    watch_.until(talk_.socket, Clock::now() + kGoodbye);
    talk_.heard = 0;
    talk_.until = Clock::now() + kGoodbye;
    curl_.reset();
}

/**
 * Hand one mail over
 */
Outcome Connection::send(const std::string &from, const std::string &to, const std::string &message)
{
    bool used = talk_.logged_in;
    Outcome outcome = send_once(from, to, message);

    // Many servers close after a mail or after a few, and the end arrives when the next mail is on its way already. A new connection works then. Nothing of the
    // text was given away, so no mail goes out twice, and a server that let its time run out doesn't get it twice
    if (used && outcome.stage != Stage::Sent && (outcome.code == 0 || outcome.code == 421) && !outcome.day_is_full && !outcome.stopped && talk_.opened == 0 && talk_.given == 0 &&
        Clock::now() < talk_.until)
    {
        if (talk_.socket >= 0)
        {
            ::shutdown(talk_.socket, SHUT_RDWR);
        }

        auto took = outcome.took;

        outcome = send_once(from, to, message);
        outcome.took += took;
    }

    // It still owes the answer to this text. On the same connection the next mail would take it for its own
    if (outcome.stage != Stage::Sent && talk_.given > 0 && talk_.refused == 0 && talk_.socket >= 0)
    {
        ::shutdown(talk_.socket, SHUT_RDWR);
    }

    return outcome;
}

/**
 * Hand one mail over, on the connection that is there or on a new one
 */
Outcome Connection::send_once(const std::string &from, const std::string &to, const std::string &message)
{
    auto start = Clock::now();
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipients(curl_slist_append(nullptr, ("<" + to + ">").c_str()), curl_slist_free_all);

    talk_.opened = 0;
    talk_.blocked = false;
    talk_.stage = talk_.logged_in ? Stage::Sender : Stage::Connect;
    talk_.last = 0;
    talk_.refused = 0;
    talk_.day_is_full = false;
    talk_.heard = 0;
    talk_.text = message.data();
    talk_.size = message.size();
    talk_.given = 0;
    talk_.whole = false;
    talk_.without_login = false;
    talk_.until = start + kTalk;
    watch_.until(talk_.socket, talk_.until);

    curl_easy_setopt(curl_.get(), CURLOPT_MAIL_FROM, ("<" + from + ">").c_str());
    curl_easy_setopt(curl_.get(), CURLOPT_MAIL_RCPT, recipients.get());
    curl_easy_setopt(curl_.get(), CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(message.size()));

    CURLcode result = curl_easy_perform(curl_.get());

    curl_easy_setopt(curl_.get(), CURLOPT_MAIL_RCPT, nullptr);

    Outcome outcome;

    outcome.took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    outcome.code = talk_.refused;

    if (result == CURLE_OK)
    {
        outcome.stage = Stage::Sent;
        outcome.code = 0;

        return outcome;
    }

    outcome.blocked = talk_.blocked;
    outcome.stopped = watch_.ended();

    // What curl says about TLS comes first, the words of a server without it are worth nothing
    if (result == CURLE_PEER_FAILED_VERIFICATION)
    {
        outcome.stage = Stage::Secure;
        outcome.wrong_name = true;
    }
    else if (result == CURLE_USE_SSL_FAILED || result == CURLE_SSL_CONNECT_ERROR)
    {
        outcome.stage = Stage::Secure;
    }
    else if (talk_.without_login)
    {
        outcome.stage = Stage::Login;
        outcome.no_login = true;
        outcome.code = 0;
    }
    else if (talk_.logged_in)
    {
        outcome.stage = talk_.stage == Stage::Sent ? Stage::Text : talk_.stage;
        outcome.unsure = talk_.whole && talk_.refused == 0 && result != CURLE_SEND_ERROR; // With this one the end of the text never left
        outcome.day_is_full = talk_.day_is_full;
    }
    else if (talk_.asked)
    {
        // Refused, or it went away with the password
        outcome.stage = Stage::Login;
    }
    else if (result == CURLE_LOGIN_DENIED)
    {
        outcome.stage = Stage::Login;
        outcome.no_login = talk_.refused == 0;
    }
    else if (result == CURLE_SEND_ERROR && talk_.secure && talk_.refused != 0)
    {
        // curl offered the mail to a server that asked for no login, and an honest one refuses it
        outcome.stage = Stage::Login;
        outcome.no_login = true;
    }
    else
    {
        outcome.stage = Stage::Connect;
    }

    return outcome;
}
