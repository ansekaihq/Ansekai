#include "engine/net/socket/socket.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Socket = engine::net::socket::Socket;

Socket::Socket(Socket::Type type, Socket::Mode mode) : type_(type), mode_(mode)
{
}

void Socket::Init()
{
    is_self_structured_ = false;

    fd_ = -1;

    if (type_ == Type::LISTENER)
    {
        if (mode_ == Mode::TCP)
            fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        else if (mode_ == Mode::UDP)
            fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);

        int opt = 1;

        // Reuse Addr and Port
        setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        setsockopt(fd_, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));

        /**
         * Make Socket Non Blocking
         */
        MakeNonBlocking();

        sockaddr_in addr{0};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(mode_ == Mode::TCP ? Config::GetTcpPort() : Config::GetUdpPort());

        is_self_structured_ = true;

        switch (mode_)
        {
        case Mode::TCP:
        {
            int bind_ret = bind(fd_, (sockaddr *)&addr, sizeof(addr));

            if (bind_ret < 0)
                fmt::println("{} {} Error accourded while bind socket: {}",
                             fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                             fmt::format(fg(fmt::color::medium_sea_green) | fmt::emphasis::bold, "[{}]", "TCP"),
                             std::strerror(-bind_ret));

            int listen_ret = listen(fd_, SOMAXCONN);

            if (listen_ret < 0)
                fmt::println("{} Error accourded while listen socket: {}",
                             fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                             std::strerror(-listen_ret));

            break;
        }

        case Mode::UDP:
        {
            int ret = bind(fd_, (sockaddr *)&addr, sizeof(addr));

            if (ret < 0)
                fmt::println("{} {} Error accourded while bind socket: {}",
                             fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                             fmt::format(fg(fmt::color::medium_sea_green) | fmt::emphasis::bold, "[{}]", "UDP"),
                             std::strerror(-ret));

            break;
        }
        }
    }
}

void Socket::Close()
{
}

/**
 * Get & Set FD
 */
void Socket::SetFileDescriptor(int fd)
{
    if (is_self_structured_)
        fmt::println("{} Socket is on the self structurd mode, you can't change the file descriptor number!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));
    else
        fd_ = fd;
}

int Socket::GetFileDescriptor()
{
    return fd_;
}

/**
 * Make Non Blocking Socket
 */
void Socket::MakeNonBlocking()
{
    int flags = fcntl(fd_, F_GETFL, 0);
    if (flags == -1)
    {
        fmt::println("{} Error accourded while F_GETFL: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-flags));
    }

    if (fcntl(fd_, F_SETFL, flags | O_NONBLOCK) == -1)
    {
        fmt::println("{} Error accourded while F_SETFL: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-flags));
    }
}