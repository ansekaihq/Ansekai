#pragma once

#include <cstdint>
#include <string>

namespace ansekai::core
{
    struct Config
    {
        std::string database_url;
        std::string address;
        uint16_t port;
        std::string public_url;
        bool secure_cookies;
        std::string google_client_id;
        std::string google_client_secret;
        std::string google_token_url;
        std::string tls_certificate; // Empty keeps the TLS port closed
        std::string tls_key;
        uint16_t tls_port;
        uint16_t webtransport_port; // UDP for rooms in browsers, the same number as TLS unless set, 0 keeps it closed
        std::string link_address;
        uint16_t tcp_port;
        uint16_t udp_port;
        bool insecure_link; // Hands out keys without TLS, only for a machine of a developer
        bool login_enabled; // False closes signing in and signing up to the panel, sessions that are open keep working
        std::string storage_path; // Folder of the files of the Storage module, empty means the storage folder of the backend
        std::string cache_path;   // Folder of the cache on disk, emptied at every start, empty means the cache folder of the backend
        int64_t cache_memory;     // Bytes of memory that the caches of every game on this server share
        std::string network_key;   // A new server joins this network at start instead of waiting for the setup page
        std::string network_seeds; // Members to ask for the join, split by commas
        std::string node_name;     // How the others reach this server, empty means the host of the public URL
        std::string gossip_address; // Members watch each other over UDP here, empty means the link address
        uint16_t gossip_port;
        uint16_t peer_port; // Members call this server over TCP and QUIC here, 0 leaves them HTTP only
        int status_minute_seconds; // How long a minute of the status is, the tests make it a second
        std::string region; // Where this server is, a new game picks a region and stays on a server of it
        bool insecure_network; // Lets members talk over plain HTTP, only for a machine of a developer
        std::string scylla_hosts;    // ScyllaDB that keeps usage and logs for the whole network, empty keeps them on this server
        uint16_t scylla_port;
        std::string scylla_keyspace;
        int scylla_replication;      // Copies of every row in each datacenter, 3 for a real cluster
        std::string scylla_datacenter; // The datacenter near this server, empty lets the driver pick
        std::string smtp_host;       // Mail server of the mails to accounts, empty sends none
        uint16_t smtp_port;
        std::string smtp_security;   // starttls, tls or none
        std::string smtp_username;
        std::string smtp_password;
        std::string mail_from;       // Like Ansekai <no-reply@ansekai.app>
        std::string mail_reply_to;   // Where answers go, empty leaves them at the sender
        std::string paddle_environment;    // sandbox or production
        std::string paddle_api_url;        // Empty means the API of the environment, the tests give a fake one
        std::string paddle_api_key;        // Empty turns payments off
        std::string paddle_webhook_secret; // Of the notification destination that calls /api/billing/paddle
        std::string paddle_client_token;   // For Paddle.js in the browser, it can only open checkouts
        std::string paddle_prices;         // plan:interval:price_id split by commas, like studio:month:pri_01...
        std::string paddle_usage_product;  // The product that the use above a plan is charged under
        int billing_usage_seconds = 600;   // How often the main looks for a month to charge, the tests can't wait ten minutes
    };

    // Read KEY=VALUE lines to the environment, real values of the process win, a missing file is fine
    void load_env_file(const std::string &path);

    // Read the config from the environment, throws std::runtime_error if something required is missing
    Config load_config();
} // namespace ansekai::core
