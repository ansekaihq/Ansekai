#include "ansekai/site/aws.hpp"

#include "ansekai/auth/crypto.hpp"

#include <format>
#include <string_view>

/**
 * Usings
 */
using ansekai::site::aws::Call;
using ansekai::site::aws::Key;

namespace
{
    std::string bytes_of(std::string_view hex)
    {
        std::string bytes;

        for (std::size_t at = 0; at + 1 < hex.size(); at += 2)
        {
            bytes.push_back(static_cast<char>(std::stoi(std::string(hex.substr(at, 2)), nullptr, 16)));
        }

        return bytes;
    }

    std::string hmac(const std::string &key, const std::string &text)
    {
        return bytes_of(ansekai::auth::hmac_sha256_hex(key, text));
    }
} // namespace

/**
 * Sign a call
 */
std::vector<std::string> ansekai::site::aws::signed_headers(const Key &key, const Call &call, std::chrono::sys_seconds now, const std::string &method)
{
    std::string stamp = std::format("{:%Y%m%dT%H%M%SZ}", now);
    std::string day = stamp.substr(0, 8);
    std::string scope = day + "/" + call.region + "/" + call.service + "/aws4_request";

    // In the order of the alphabet, and only those that are there
    std::string names = "host;x-amz-date";
    std::string lines = "host:" + call.host + "\nx-amz-date:" + stamp + "\n";

    if (!call.type.empty())
    {
        names = "content-type;" + names;
        lines = "content-type:" + call.type + "\n" + lines;
    }

    if (!call.target.empty())
    {
        names += ";x-amz-target";
        lines += "x-amz-target:" + call.target + "\n";
    }

    std::string canonical = method + "\n" + call.path + "\n\n" + lines + "\n" + names + "\n" + ansekai::auth::sha256_hex(call.body);
    std::string to_sign = "AWS4-HMAC-SHA256\n" + stamp + "\n" + scope + "\n" + ansekai::auth::sha256_hex(canonical);
    std::string secret = hmac(hmac(hmac(hmac("AWS4" + key.secret, day), call.region), call.service), "aws4_request");
    std::vector<std::string> headers{"X-Amz-Date: " + stamp, "Authorization: AWS4-HMAC-SHA256 Credential=" + key.id + "/" + scope + ", SignedHeaders=" + names +
                                                                 ", Signature=" + ansekai::auth::hmac_sha256_hex(secret, to_sign)};

    if (!call.type.empty())
    {
        headers.push_back("Content-Type: " + call.type);
    }

    if (!call.target.empty())
    {
        headers.push_back("X-Amz-Target: " + call.target);
    }

    return headers;
}
