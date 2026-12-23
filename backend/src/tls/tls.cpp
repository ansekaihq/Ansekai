#include "ansekai/tls/tls.hpp"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/ssl.h>

#include <array>
#include <iostream>
#include <stdexcept>

/**
 * Usings
 */
using Context = ansekai::tls::Context;
using Session = ansekai::tls::Session;

/**
 * Constants
 */
constexpr std::size_t kChunkSize = 16 * 1024;
constexpr std::size_t kKeptOutput = 64 * 1024; // Bytes the memory of an answer keeps for the next one

// A client that knows the hybrid groups gets a key that a quantum computer can't open later
constexpr const char *kGroups = "X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:X25519:secp256r1:secp384r1";

/**
 * Load PEM files
 */
Context::Context(const std::string &certificate, const std::string &private_key) : context_(SSL_CTX_new(TLS_server_method()))
{
    if (context_ == nullptr)
    {
        throw std::runtime_error("tls context failed");
    }

    SSL_CTX_set_min_proto_version(context_, TLS1_2_VERSION);

    // A connection that waits holds no buffers of records
    SSL_CTX_set_mode(context_, SSL_MODE_RELEASE_BUFFERS);

    // An OpenSSL without the hybrid groups keeps its own list, the log tells it instead of a quiet classical key
    if (SSL_CTX_set1_groups_list(context_, kGroups) != 1)
    {
        ERR_clear_error();
        std::cerr << "tls: OpenSSL doesn't know the groups " << kGroups << ", its own list stays" << std::endl;
    }

    if (SSL_CTX_use_certificate_chain_file(context_, certificate.c_str()) != 1 ||
        SSL_CTX_use_PrivateKey_file(context_, private_key.c_str(), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(context_) != 1)
    {
        SSL_CTX_free(context_);
        throw std::runtime_error("tls certificate or key can't be used");
    }
}

/**
 * Destructor
 */
Context::~Context()
{
    SSL_CTX_free(context_);
}

ssl_ctx_st *Context::native() const
{
    return context_;
}

/**
 * Prepare the memory that stands between TLS and the network
 */
Session::Session(const Context &context)
    : ssl_(SSL_new(context.native())), in_(BIO_new(BIO_s_mem())), out_(BIO_new(BIO_s_mem()))
{
    SSL_set_bio(ssl_, in_, out_);
    SSL_set_accept_state(ssl_);
}

/**
 * Destructor
 */
Session::~Session()
{
    SSL_free(ssl_);
}

/**
 * Take bytes from the network
 */
bool Session::feed(std::string_view cipher, std::string &plain)
{
    BIO_write(in_, cipher.data(), static_cast<int>(cipher.size()));

    std::array<char, kChunkSize> chunk;

    while (true)
    {
        int size = SSL_read(ssl_, chunk.data(), static_cast<int>(chunk.size()));

        if (size > 0)
        {
            plain.append(chunk.data(), static_cast<std::size_t>(size));
            continue;
        }

        int error = SSL_get_error(ssl_, size);

        ERR_clear_error();

        return error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE || error == SSL_ERROR_ZERO_RETURN;
    }
}

/**
 * Take plain text to send
 */
bool Session::write(std::string_view plain)
{
    if (plain.empty())
    {
        return true;
    }

    int written = SSL_write(ssl_, plain.data(), static_cast<int>(plain.size()));

    ERR_clear_error();

    return written == static_cast<int>(plain.size());
}

/**
 * Tell the peer that this side is done
 */
void Session::close()
{
    SSL_shutdown(ssl_);
    ERR_clear_error();
}

/**
 * Get the bytes that must go to the network
 */
std::string Session::output()
{
    std::string bytes;
    std::array<char, kChunkSize> chunk;

    while (true)
    {
        int size = BIO_read(out_, chunk.data(), static_cast<int>(chunk.size()));

        if (size <= 0)
        {
            break;
        }

        bytes.append(chunk.data(), static_cast<std::size_t>(size));
    }

    // The memory of a BIO only grows: after a big answer it gets a new one, a socket that stays open for hours doesn't keep the size of its biggest
    if (bytes.size() > kKeptOutput)
    {
        if (BIO *fresh = BIO_new(BIO_s_mem()); fresh != nullptr)
        {
            SSL_set0_wbio(ssl_, fresh);
            out_ = fresh;
        }
    }

    return bytes;
}
