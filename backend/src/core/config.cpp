#include "ansekai/core/config.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string_view>

/**
 * Constants
 */
constexpr const char *kGoogleTokenUrl = "https://oauth2.googleapis.com/token";
constexpr const char *kGoogleKeysUrl = "https://www.googleapis.com/oauth2/v3/certs";

namespace
{
    std::string_view trim(std::string_view text)
    {
        std::size_t start = text.find_first_not_of(" \t\r");

        if (start == std::string_view::npos)
        {
            return {};
        }

        return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
    }

    std::string env_or(const char *name, const char *fallback)
    {
        const char *value = std::getenv(name);

        return value != nullptr && *value != '\0' ? value : fallback;
    }
} // namespace

/**
 * Read KEY=VALUE lines to the environment
 */
void ansekai::core::load_env_file(const std::string &path)
{
    std::ifstream file(path);
    std::string line;

    while (std::getline(file, line))
    {
        std::string_view text = trim(line);
        std::size_t equals = text.find('=');

        if (text.empty() || text.front() == '#' || equals == std::string_view::npos)
        {
            continue;
        }

        std::string name(trim(text.substr(0, equals)));
        std::string_view value = trim(text.substr(equals + 1));

        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
        {
            value = value.substr(1, value.size() - 2);
        }

        ::setenv(name.c_str(), std::string(value).c_str(), 0);
    }
}

/**
 * Read the config from the environment
 */
ansekai::core::Config ansekai::core::load_config()
{
    Config config;

    config.database_url = env_or("DATABASE_URL", "");
    config.database_timeout_seconds = std::max(1, std::stoi(env_or("ANSEKAI_DATABASE_TIMEOUT", "30")));
    config.database_wait_seconds = std::max(0, std::stoi(env_or("ANSEKAI_DATABASE_WAIT", "60")));
    config.address = env_or("ANSEKAI_ADDRESS", "127.0.0.1");
    config.port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_PORT", "4000")));
    config.public_url = env_or("ANSEKAI_PUBLIC_URL", "http://localhost:3000");
    config.secure_cookies = env_or("ANSEKAI_SECURE_COOKIES", "false") == "true";
    config.google_client_id = env_or("GOOGLE_CLIENT_ID", "");
    config.google_client_secret = env_or("GOOGLE_CLIENT_SECRET", "");
    config.google_token_url = env_or("GOOGLE_TOKEN_URL", kGoogleTokenUrl);
    config.google_keys_url = env_or("GOOGLE_KEYS_URL", kGoogleKeysUrl);
    config.itch_url = env_or("ITCH_URL", "https://itch.io");
    config.tls_certificate = env_or("ANSEKAI_TLS_CERT", "");
    config.tls_key = env_or("ANSEKAI_TLS_KEY", "");
    config.tls_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_TLS_PORT", "4443")));
    config.status_minute_seconds = std::max(1, std::stoi(env_or("ANSEKAI_STATUS_MINUTE", "60")));
    config.metrics_minute_seconds = std::max(1, std::stoi(env_or("ANSEKAI_METRICS_MINUTE", "60")));
    config.keep_deleted_seconds = std::max(0, std::stoi(env_or("ANSEKAI_KEEP_DELETED", "172800")));
    config.file_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_FILE_CHECK", "86400")));
    config.guest_sweep_seconds = std::max(1, std::stoi(env_or("ANSEKAI_GUEST_SWEEP", "3600")));
    config.releases_path = env_or("ANSEKAI_RELEASES_PATH", "/opt/ansekai/releases");
    config.release_state_path = env_or("ANSEKAI_RELEASE_STATE", "/var/lib/ansekai-release");
    config.copies_path = env_or("ANSEKAI_COPIES_PATH", "/var/backups/ansekai-out");
    config.copy_token_path = env_or("ANSEKAI_COPY_TOKEN", "/run/ansekai-copy.token");
    config.root_path = env_or("ANSEKAI_ROOT_PATH", "/etc/ansekai");
    config.life_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_LIFE_CHECK", "60")));
    config.admin_second_step = env_or("ANSEKAI_ADMIN_SECOND_STEP", "true") != "false";
    config.secret_key_path = env_or("ANSEKAI_SECRET_KEY_FILE", "/etc/ansekai/secret.key");
    config.release_keys_path = env_or("ANSEKAI_RELEASE_KEYS", "/etc/ansekai/release-keys.json");
    config.root_key_path = env_or("ANSEKAI_ROOT_KEY", "/etc/ansekai/root.pub");
    config.office_path = env_or("ANSEKAI_OFFICE_FILE", "/var/lib/ansekai/office.json");
    config.office_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_OFFICE_CHECK", "60")));
    config.update_path = env_or("ANSEKAI_UPDATE_PATH", "/var/lib/ansekai/update");
    config.update_empty_seconds = std::max(1, std::stoi(env_or("ANSEKAI_UPDATE_EMPTY", "600")));
    config.os_updates_path = env_or("ANSEKAI_OS_UPDATES", "/var/lib/ansekai/os-updates.json");
    config.members_path = env_or("ANSEKAI_MEMBERS_FILE", "/var/lib/ansekai/members");
    config.rollout_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_ROLLOUT_CHECK", "15")));
    config.metrics_token = env_or("ANSEKAI_METRICS_TOKEN", "");
    config.frontend_secret = env_or("ANSEKAI_FRONTEND_SECRET", "");
    config.setup_token = env_or("ANSEKAI_SETUP_TOKEN", "");
    config.peer_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_PEER_PORT", "4006")));
    config.webtransport_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_WEBTRANSPORT_PORT", std::to_string(config.tls_port).c_str())));
    config.address_limit = static_cast<std::size_t>(std::max(1, std::stoi(env_or("ANSEKAI_ADDRESS_LIMIT", "256"))));
    config.socket_quiet = std::max(15, std::stoi(env_or("ANSEKAI_SOCKET_QUIET", "90")));
    config.link_address = env_or("ANSEKAI_LINK_ADDRESS", "127.0.0.1");
    config.tcp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_TCP_PORT", "4001")));
    config.udp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_UDP_PORT", "4002")));
    config.insecure_link = env_or("ANSEKAI_INSECURE_LINK", "false") == "true";
    config.storage_path = env_or("ANSEKAI_STORAGE_PATH", "");
    config.cache_path = env_or("ANSEKAI_CACHE_PATH", "");
    config.cache_memory = std::stoll(env_or("ANSEKAI_CACHE_MEMORY", "256")) * 1000 * 1000; // Megabytes
    config.login_enabled = env_or("ANSEKAI_LOGIN", "true") != "false";
    config.site_limit = std::max(1, std::stoi(env_or("ANSEKAI_SITE_LIMIT", "3000")));
    config.auth_limit = std::max(1, std::stoi(env_or("ANSEKAI_AUTH_LIMIT", "30")));
    config.network_key = env_or("ANSEKAI_NETWORK_KEY", "");
    config.node_name = env_or("ANSEKAI_NODE_NAME", "");
    config.gossip_address = env_or("ANSEKAI_GOSSIP_ADDRESS", config.link_address.c_str());
    config.gossip_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_GOSSIP_PORT", "4004")));
    config.region = env_or("ANSEKAI_REGION", "");
    config.insecure_network = env_or("ANSEKAI_INSECURE_NETWORK", "false") == "true";
    config.scylla_hosts = env_or("ANSEKAI_SCYLLA_HOSTS", "");
    config.scylla_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_SCYLLA_PORT", "9042")));
    config.scylla_keyspace = env_or("ANSEKAI_SCYLLA_KEYSPACE", "ansekai");
    config.scylla_replication = std::stoi(env_or("ANSEKAI_SCYLLA_REPLICATION", "1"));
    config.scylla_datacenter = env_or("ANSEKAI_SCYLLA_DATACENTER", "");
    config.scylla_user = env_or("ANSEKAI_SCYLLA_USER", "");
    config.scylla_password = env_or("ANSEKAI_SCYLLA_PASSWORD", "");
    config.scylla_ca = env_or("ANSEKAI_SCYLLA_CA", "");
    config.smtp_host = env_or("ANSEKAI_SMTP_HOST", "");
    config.smtp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_SMTP_PORT", "587")));
    config.smtp_security = env_or("ANSEKAI_SMTP_SECURITY", "starttls");
    config.smtp_username = env_or("ANSEKAI_SMTP_USERNAME", "");
    config.smtp_password = env_or("ANSEKAI_SMTP_PASSWORD", "");
    config.mail_from = env_or("ANSEKAI_MAIL_FROM", "Ansekai <no-reply@ansekai.app>");
    config.mail_reply_to = env_or("ANSEKAI_MAIL_REPLY_TO", "");
    config.mail_test_server = env_or("ANSEKAI_MAIL_TEST", "");
    config.ses_region = env_or("ANSEKAI_SES_REGION", "");
    config.ses_key_id = env_or("ANSEKAI_SES_KEY_ID", "");
    config.ses_secret = env_or("ANSEKAI_SES_SECRET", "");
    config.ses_domain = env_or("ANSEKAI_SES_DOMAIN", "");
    config.ses_set = env_or("ANSEKAI_SES_SET", "");
    config.ses_queue = env_or("ANSEKAI_SES_QUEUE", "");
    config.ses_url = env_or("ANSEKAI_SES_URL", "");
    config.paddle_environment = env_or("ANSEKAI_PADDLE_ENVIRONMENT", "sandbox");
    config.paddle_api_url = env_or("ANSEKAI_PADDLE_API_URL", "");

    // ANSEKAI_PADDLE_SANDBOX_API_KEY and the like, the settings without the name of an environment are the ones of ANSEKAI_PADDLE_ENVIRONMENT
    for (auto [name, account] : {std::pair{"SANDBOX", &config.paddle_sandbox}, std::pair{"PRODUCTION", &config.paddle_production}})
    {
        bool named = config.paddle_environment == (std::string_view(name) == "SANDBOX" ? "sandbox" : "production");
        auto read = [&](const std::string &field)
        {
            std::string value = env_or(("ANSEKAI_PADDLE_" + std::string(name) + "_" + field).c_str(), "");
            return value.empty() && named ? env_or(("ANSEKAI_PADDLE_" + field).c_str(), "") : value;
        };

        account->api_key = read("API_KEY");
        account->webhook_secret = read("WEBHOOK_SECRET");
        account->client_token = read("CLIENT_TOKEN");
        account->prices = read("PRICES");
        account->usage_product = read("USAGE_PRODUCT");
    }
    config.billing_usage_seconds = std::max(1, std::stoi(env_or("ANSEKAI_BILLING_USAGE_EVERY", "600")));
    config.billing_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_BILLING_CHECK_EVERY", "3600")));
    config.billing_week_seconds = std::max(1, std::stoi(env_or("ANSEKAI_BILLING_WEEK", "604800")));
    config.usage_dollars_an_hour = std::clamp(std::stoi(env_or("ANSEKAI_USAGE_DOLLARS_AN_HOUR", "20")), 1, 1000000);
    config.log_megabytes = std::clamp<int64_t>(std::stoll(env_or("ANSEKAI_LOG_MEGABYTES", "1024")), 0, 1024 * 1024);
    config.log_spare_megabytes = std::clamp<int64_t>(std::stoll(env_or("ANSEKAI_LOG_SPARE_MEGABYTES", "2048")), 0, 1024 * 1024 * 1024);
    config.log_minute_seconds = std::max(1, std::stoi(env_or("ANSEKAI_LOG_MINUTE", "60")));
    config.log_compare_seconds = std::max(0, std::stoi(env_or("ANSEKAI_LOG_COMPARE_EVERY", "0")));
    config.spend_check_seconds = std::max(1, std::stoi(env_or("ANSEKAI_SPEND_CHECK_EVERY", "30")));
    config.aws_access_key_id = env_or("ANSEKAI_AWS_ACCESS_KEY_ID", "");
    config.aws_secret_access_key = env_or("ANSEKAI_AWS_SECRET_ACCESS_KEY", "");
    config.operations_url = env_or("ANSEKAI_OPERATIONS_URL", "");
    config.operations_seconds = std::max(1, std::stoi(env_or("ANSEKAI_OPERATIONS_EVERY", "21600")));
    config.costs_seconds = std::max(1, std::stoi(env_or("ANSEKAI_COSTS_EVERY", "86400")));
    config.store_grace_seconds = std::max(0, std::stoi(env_or("ANSEKAI_STORE_GRACE", "86400")));

    if (config.smtp_security != "starttls" && config.smtp_security != "tls" && config.smtp_security != "none")
    {
        throw std::runtime_error("ANSEKAI_SMTP_SECURITY is starttls, tls or none");
    }

    if (config.paddle_environment != "sandbox" && config.paddle_environment != "production")
    {
        throw std::runtime_error("ANSEKAI_PADDLE_ENVIRONMENT is sandbox or production");
    }

    if (config.database_url.empty())
    {
        throw std::runtime_error("DATABASE_URL is not set");
    }

    return config;
}
