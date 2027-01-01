#pragma once

#include <cstdint>
#include <string>

namespace ansekai::core
{
    struct Config
    {
        std::string database_url;
        int database_timeout_seconds = 30; // A query that takes longer gives up, a database that hangs can't hold the workers for ever
        int database_wait_seconds = 60;    // A start waits this long for a database that restarts with it, like after an update of PostgreSQL
        std::string address;
        uint16_t port;
        std::string public_url;
        bool secure_cookies;
        std::string google_client_id;
        std::string itch_url;     // Where itch.io is, the tests have one of their own
        std::string google_client_secret;
        std::string google_token_url;
        std::string google_keys_url; // Where the ID tokens of players are checked against
        std::string tls_certificate; // Empty keeps the TLS port closed
        std::string tls_key;
        uint16_t tls_port;
        std::size_t address_limit;  // Connections one address has at once on each port of players; the ones of this machine, like those of Caddy, aren't counted over HTTP
        int socket_quiet;           // Seconds after which a WebSocket that answers no ping is closed, it is asked after a third of them
        uint16_t webtransport_port; // UDP for rooms in browsers, the same number as TLS unless set, 0 keeps it closed
        std::string link_address;
        uint16_t tcp_port;
        uint16_t udp_port;
        bool insecure_link; // Hands out keys without TLS, only for a machine of a developer
        bool login_enabled; // False closes signing in and signing up to the panel, sessions that are open keep working
        int site_limit;     // Requests a minute of one address to the site and the panel, games have the limits their developers set
        int auth_limit;     // Of those, the ones that sign in, sign up or send a code: each of them hashes a password or mails
        std::string storage_path; // Folder of the files of the Storage module, empty means the storage folder of the backend
        std::string cache_path;   // Folder of the cache on disk, emptied at every start, empty means the cache folder of the backend
        int64_t cache_memory;     // Bytes of memory that the caches of every game on this server share
        std::string network_key;   // A join code, a new server joins with it at its first start instead of waiting for the setup page
        std::string node_name;     // How the others reach this server, empty means the host of the public URL
        std::string gossip_address; // Members watch each other over UDP here, empty means the link address
        uint16_t gossip_port;
        uint16_t peer_port; // Members call this server over TCP and QUIC here, 0 leaves them HTTP only
        int status_minute_seconds; // How long a minute of the status is, the tests make it a second
        int metrics_minute_seconds; // How long a minute of the graphs is, the tests make it a second
        int keep_deleted_seconds;   // How long the bytes of a deleted file stay on the disk, two days: a backup of the database from before still finds them
        int file_check_seconds;     // How often the files are compared with the database, a day
        int guest_sweep_seconds;    // How often idle guests are deleted, an hour, the tests make it a second
        std::string releases_path;     // The packages of releases this server has, members take them from here
        std::string release_state_path; // What release.sh installed here: its manifest and the sequences it saw
        std::string copies_path;       // The locked copies of this server that ansekai-backup leaves for the members that keep them
        std::string copy_token_path;   // While ansekai-backup runs its token stands here, with it root reads the files of the store for a locked copy
        std::string root_path;         // Root says here that this machine isn't the server now: the folder restoring while it is brought back, moved once it left
        int life_check_seconds;        // How often this server asks its own name whether it lives on another machine by now, the tests make it a second
        bool admin_second_step;         // An admin without a second step sets one up before anything else of the admin side opens, the tests of the panel turn it off
        std::string secret_key_path;    // The key that locks the secrets of site_settings, 64 hex letters, made at the first start when the folder lets it
        std::string release_keys_path;  // The list of release keys, signed with the root key
        std::string root_key_path;      // The public half of the root key of the owner, it signs the paper of a main that came back out of a copy too
        std::string office_path;        // What the main did with money is counted here too, so it notices an older database under it
        int office_check_seconds;       // How often a main asks the others whether it still is one, a minute, the tests make it a second
        std::string update_path;        // release.sh asks for an update here and this server tells how many rooms are left
        int update_empty_seconds;       // An empty room of a server that updates closes after this, ten minutes, the tests make it shorter
        std::string os_updates_path;    // ansekai-os-check counts the security updates of the system that wait here
        std::string members_path;       // The addresses of the other members, ansekai-firewall opens gossip and the calls of members to them alone
        int rollout_check_seconds;      // How often the main looks at its rollout, the tests make it shorter
        std::string setup_token;     // The setup asks for it when it is set: every user of the machine reaches the port of the panel, only who installed it knows this
        std::string frontend_secret; // Caddy and the panel of this machine send it, only then a request names its visitor or is this machine
        std::string metrics_token;  // A Prometheus on another machine sends it as a bearer token to /metrics, empty lets only this machine in
        std::string region; // Where this server is, a new game picks a region and stays on a server of it
        bool insecure_network; // Lets members talk over plain HTTP, only for a machine of a developer
        std::string scylla_hosts;    // ScyllaDB that keeps usage and logs for the whole network. Empty keeps the logs on this server and shares the usage over the main
        uint16_t scylla_port;
        std::string scylla_keyspace;
        int scylla_replication;      // Copies of every row in each datacenter, 3 for a real cluster
        std::string scylla_datacenter; // The datacenter near this server, empty lets the driver pick
        std::string scylla_user;       // The login, the one the admin typed on the network page counts before it
        std::string scylla_password;
        std::string scylla_ca;         // The certificate of who signed the one of the cluster as PEM, it turns TLS on
        std::string smtp_host;       // Mail server of the mails to accounts, empty sends none
        uint16_t smtp_port;
        std::string smtp_security;   // starttls, tls or none
        std::string smtp_username;
        std::string smtp_password;
        std::string mail_from;       // Like Ansekai <no-reply@ansekai.app>
        std::string mail_reply_to;   // Where answers go, empty leaves them at the sender
        std::string ses_region;       // Amazon SES for the addresses of ours, only the main reads these. All of them or none
        std::string ses_key_id;
        std::string ses_secret;
        std::string ses_domain;       // Of the addresses, like ansekai.games
        std::string ses_set;          // The configuration set, it tells the queue what became of the mails
        std::string ses_queue;        // The address of that queue
        std::string ses_url;          // Only the tests: their own Amazon
        std::string mail_test_server; // The mail server of the tests for the mails of games, a name below .test that leads to this machine
        std::string paddle_environment;    // The one in use until the admin picks one on the admin side: sandbox or production
        std::string paddle_api_url;        // Empty means the API of the environment, the tests give a fake one

        // One Paddle account of each environment, sandbox to try and production to sell, the admin switches between them
        struct PaddleAccount
        {
            std::string api_key;        // Empty leaves this environment off
            std::string webhook_secret; // Of the notification destination that calls /api/billing/paddle
            std::string client_token;   // For Paddle.js in the browser, it can only open checkouts
            std::string prices;         // Only from before 1.25.0, the first start takes it into the database: plan:interval:price_id split by commas, like studio:month:pri_01...
            std::string usage_product;  // The product that the use above a plan is charged under
        };

        PaddleAccount paddle_sandbox;
        PaddleAccount paddle_production;
        int billing_usage_seconds = 600;   // How often the main looks for a month to charge, the tests can't wait ten minutes
        int billing_check_seconds = 3600;
        int billing_week_seconds = 7 * 24 * 3600; // How often the use above a plan is charged, the tests make a week short
        std::string aws_access_key_id;     // A key that only reads costs (ce:GetCostAndUsage), empty leaves the costs of EC2 off
        std::string aws_secret_access_key;
        std::string operations_url;        // Empty reaches GitHub, the stores and AWS, the tests give one fake server for all
        int operations_seconds = 6 * 3600; // How often the main looks at the stores
        int costs_seconds = 24 * 3600;     // How often it asks AWS, every ask costs a cent
        int store_grace_seconds = 24 * 3600; // A store behind longer than this is an alert, a review takes a while
        int usage_dollars_an_hour = 20;           // How fast the use of one account on one server may grow before the main asks the admin, without ScyllaDB
        int64_t log_megabytes = 1024;       // The most the log of changes of a main takes on the disk, 0 keeps none
        int64_t log_spare_megabytes = 2048; // It turns itself off when the disk has less than this left
        int log_minute_seconds = 60;        // How often it looks at itself, the tests make it a second
        int log_compare_seconds = 0;        // How often the tables are compared with it, 0 is once a night, the tests can't wait for one
        int spend_check_seconds = 30;             // How often every server compares the use of its games with their overage limits  // How often it asks Paddle itself: notifications that never arrived, subscriptions past their period
    };

    // Read KEY=VALUE lines to the environment, real values of the process win, a missing file is fine
    void load_env_file(const std::string &path);

    // Read the config from the environment, throws std::runtime_error if something required is missing
    Config load_config();
} // namespace ansekai::core
