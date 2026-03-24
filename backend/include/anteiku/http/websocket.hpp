#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace anteiku::http
{
    // Most bytes of a message of a client
    inline constexpr std::size_t kMaxSocketMessage = 16 * 1024;

    enum class Opcode : uint8_t
    {
        Continuation = 0,
        Text = 1,
        Binary = 2,
        Close = 8,
        Ping = 9,
        Pong = 10
    };

    enum class FrameStatus
    {
        Done,
        Incomplete, // More bytes are needed
        Invalid     // It breaks the rules or it is too big, the connection has to go
    };

    struct Frame
    {
        Opcode opcode = Opcode::Text;
        bool last = true;     // The message ends with this frame
        std::string payload;  // Without the mask
        std::size_t consumed = 0;
    };

    // Get the answer to the Sec-WebSocket-Key header
    std::string socket_accept_key(std::string_view key);

    // Read the first frame of the bytes that came from a client
    FrameStatus read_frame(std::string_view data, Frame &frame);

    // Make a frame for a client
    std::string make_frame(Opcode opcode, std::string_view payload);
} // namespace anteiku::http
