#include "anteiku/http/websocket.hpp"

#include <openssl/evp.h>
#include <openssl/sha.h>

#include <array>

/**
 * Usings
 */
using anteiku::http::Frame;
using anteiku::http::FrameStatus;
using anteiku::http::Opcode;

/**
 * Constants
 */
constexpr std::string_view kSocketGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"; // Fixed by RFC 6455
constexpr std::size_t kMaskSize = 4;
constexpr std::size_t kMaxControl = 125;
constexpr uint8_t kLastBit = 0x80;
constexpr uint8_t kReservedBits = 0x70;
constexpr uint8_t kOpcodeBits = 0x0f;
constexpr uint8_t kMaskBit = 0x80;
constexpr uint8_t kSizeBits = 0x7f;
constexpr uint8_t kSize16 = 126;
constexpr uint8_t kSize64 = 127;

namespace
{
    uint8_t byte_at(std::string_view data, std::size_t index)
    {
        return static_cast<uint8_t>(data[index]);
    }

    bool known_opcode(uint8_t opcode)
    {
        return opcode <= 2 || (opcode >= 8 && opcode <= 10);
    }
} // namespace

/**
 * Get the answer to the Sec-WebSocket-Key header
 */
std::string anteiku::http::socket_accept_key(std::string_view key)
{
    std::string text(key);
    text += kSocketGuid;

    std::array<unsigned char, SHA_DIGEST_LENGTH> digest{};

    SHA1(reinterpret_cast<const unsigned char *>(text.data()), text.size(), digest.data());

    std::array<unsigned char, 4 * (SHA_DIGEST_LENGTH + 2) / 3 + 1> encoded{};
    int size = EVP_EncodeBlock(encoded.data(), digest.data(), SHA_DIGEST_LENGTH);

    return std::string(reinterpret_cast<const char *>(encoded.data()), size);
}

/**
 * Read the first frame of the bytes that came from a client
 */
FrameStatus anteiku::http::read_frame(std::string_view data, Frame &frame)
{
    if (data.size() < 2)
    {
        return FrameStatus::Incomplete;
    }

    uint8_t first = byte_at(data, 0);
    uint8_t second = byte_at(data, 1);
    uint8_t opcode = first & kOpcodeBits;
    uint64_t size = second & kSizeBits;
    std::size_t header = 2;

    // A client must mask every frame, or a proxy on the way could be fooled
    if ((first & kReservedBits) != 0 || (second & kMaskBit) == 0 || !known_opcode(opcode))
    {
        return FrameStatus::Invalid;
    }

    if (size == kSize16)
    {
        if (data.size() < 4)
        {
            return FrameStatus::Incomplete;
        }

        size = static_cast<uint64_t>(byte_at(data, 2)) << 8 | byte_at(data, 3);
        header = 4;
    }
    else if (size == kSize64)
    {
        if (data.size() < 10)
        {
            return FrameStatus::Incomplete;
        }

        size = 0;

        for (std::size_t index = 2; index < 10; index++)
        {
            size = size << 8 | byte_at(data, index);
        }

        header = 10;
    }

    bool control = opcode >= static_cast<uint8_t>(Opcode::Close);

    if (size > kMaxSocketMessage || (control && (size > kMaxControl || (first & kLastBit) == 0)))
    {
        return FrameStatus::Invalid;
    }

    if (data.size() < header + kMaskSize + size)
    {
        return FrameStatus::Incomplete;
    }

    std::string_view mask = data.substr(header, kMaskSize);

    frame.opcode = static_cast<Opcode>(opcode);
    frame.last = (first & kLastBit) != 0;
    frame.payload = data.substr(header + kMaskSize, size);
    frame.consumed = header + kMaskSize + size;

    for (std::size_t index = 0; index < frame.payload.size(); index++)
    {
        frame.payload[index] ^= mask[index % kMaskSize];
    }

    return FrameStatus::Done;
}

/**
 * Make a frame for a client
 */
std::string anteiku::http::make_frame(Opcode opcode, std::string_view payload)
{
    std::string frame(1, static_cast<char>(kLastBit | static_cast<uint8_t>(opcode)));

    if (payload.size() < kSize16)
    {
        frame.push_back(static_cast<char>(payload.size()));
    }
    else if (payload.size() <= UINT16_MAX)
    {
        frame.push_back(static_cast<char>(kSize16));
        frame.push_back(static_cast<char>(payload.size() >> 8));
        frame.push_back(static_cast<char>(payload.size() & 0xff));
    }
    else
    {
        frame.push_back(static_cast<char>(kSize64));

        for (int shift = 56; shift >= 0; shift -= 8)
        {
            frame.push_back(static_cast<char>(static_cast<uint64_t>(payload.size()) >> shift & 0xff));
        }
    }

    frame += payload;

    return frame;
}
