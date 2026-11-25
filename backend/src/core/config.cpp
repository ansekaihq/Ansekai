#include "ansekai/core/config.hpp"

#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string_view>

/**
 * Constants
 */
constexpr const char *kGoogleTokenUrl = "https://oauth2.googleapis.com/token";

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
    config.address = env_or("ANSEKAI_ADDRESS", "127.0.0.1");
    config.port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_PORT", "4000")));
    config.public_url = env_or("ANSEKAI_PUBLIC_URL", "http://localhost:3000");
    config.secure_cookies = env_or("ANSEKAI_SECURE_COOKIES", "false") == "true";
    config.google_client_id = env_or("GOOGLE_CLIENT_ID", "");
    config.google_client_secret = env_or("GOOGLE_CLIENT_SECRET", "");
    config.google_token_url = env_or("GOOGLE_TOKEN_URL", kGoogleTokenUrl);
    config.tls_certificate = env_or("ANSEKAI_TLS_CERT", "");
    config.tls_key = env_or("ANSEKAI_TLS_KEY", "");
    config.tls_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_TLS_PORT", "4443")));
    config.status_minute_seconds = std::max(1, std::stoi(env_or("ANSEKAI_STATUS_MINUTE", "60")));
    config.peer_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_PEER_PORT", "4006")));
    config.webtransport_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_WEBTRANSPORT_PORT", std::to_string(config.tls_port).c_str())));
    config.link_address = env_or("ANSEKAI_LINK_ADDRESS", "127.0.0.1");
    config.tcp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_TCP_PORT", "4001")));
    config.udp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_UDP_PORT", "4002")));
    config.insecure_link = env_or("ANSEKAI_INSECURE_LINK", "false") == "true";
    config.storage_path = env_or("ANSEKAI_STORAGE_PATH", "");
    config.cache_path = env_or("ANSEKAI_CACHE_PATH", "");
    config.cache_memory = std::stoll(env_or("ANSEKAI_CACHE_MEMORY", "256")) * 1000 * 1000; // Megabytes
    config.login_enabled = env_or("ANSEKAI_LOGIN", "true") != "false";
    config.network_key = env_or("ANSEKAI_NETWORK_KEY", "");
    config.network_seeds = env_or("ANSEKAI_NETWORK_SEEDS", "");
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
    config.smtp_host = env_or("ANSEKAI_SMTP_HOST", "");
    config.smtp_port = static_cast<uint16_t>(std::stoi(env_or("ANSEKAI_SMTP_PORT", "587")));
    config.smtp_security = env_or("ANSEKAI_SMTP_SECURITY", "starttls");
    config.smtp_username = env_or("ANSEKAI_SMTP_USERNAME", "");
    config.smtp_password = env_or("ANSEKAI_SMTP_PASSWORD", "");
    config.mail_from = env_or("ANSEKAI_MAIL_FROM", "Ansekai <no-reply@ansekai.app>");
    config.mail_reply_to = env_or("ANSEKAI_MAIL_REPLY_TO", "");
    config.paddle_environment = env_or("ANSEKAI_PADDLE_ENVIRONMENT", "sandbox");
    config.paddle_api_url = env_or("ANSEKAI_PADDLE_API_URL", "");
    config.paddle_api_key = env_or("ANSEKAI_PADDLE_API_KEY", "");
    config.paddle_webhook_secret = env_or("ANSEKAI_PADDLE_WEBHOOK_SECRET", "");
    config.paddle_client_token = env_or("ANSEKAI_PADDLE_CLIENT_TOKEN", "");
    config.paddle_prices = env_or("ANSEKAI_PADDLE_PRICES", "");
    config.paddle_usage_product = env_or("ANSEKAI_PADDLE_USAGE_PRODUCT", "");
    config.billing_usage_seconds = std::max(1, std::stoi(env_or("ANSEKAI_BILLING_USAGE_EVERY", "600")));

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
