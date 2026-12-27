#pragma once

#include <cstdint>
#include <netinet/in.h>
#include <optional>
#include <string>

// A customer names the mail server this server connects to. The name may lead anywhere, also into the network of the hoster, to the metadata service of the
// cloud or back to this machine, and lead somewhere else a second later. So the name says nothing: the address of every socket is looked at when it opens
namespace ansekai::game_mail
{
    // An IPv4 address in the order of the host that belongs to the public internet
    bool public_address(uint32_t address);

    // The mail server of the end to end tests stands on this machine. One name leads there and nowhere else, only names below .test can: nobody owns them
    struct TestServer
    {
        std::string host;
        std::string address; // Of the loopback network
        uint16_t port = 0;
        std::string authority; // The file with the certificate that signed its own
    };

    // Read ANSEKAI_MAIL_TEST, "mail.test,127.0.0.1:4010,/path/ca.pem". Empty is no test server, one that leads out of this machine throws
    std::optional<TestServer> read_test_server(const std::string &setting);

    // May a socket to this address open? The test server only counts for its own name
    bool may_connect(const sockaddr_in &address, const std::string &host, const std::optional<TestServer> &test);
} // namespace ansekai::game_mail
