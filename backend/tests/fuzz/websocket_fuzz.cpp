#include "ansekai/http/websocket.hpp"

#include "check.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using ansekai::http::Frame;
using ansekai::http::FrameStatus;
using ansekai::http::Opcode;

// Bytes of a client after the upgrade, read frame by frame like a connection does
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *bytes, std::size_t size)
{
    std::string copy(reinterpret_cast<const char *>(bytes), size);
    std::string_view data(copy);

    while (!data.empty())
    {
        Frame frame;
        FrameStatus status = ansekai::http::read_frame(data, frame);

        if (status != FrameStatus::Done)
        {
            break;
        }

        FUZZ_CHECK(frame.consumed > 0 && frame.consumed <= data.size());
        FUZZ_CHECK(frame.payload.size() <= ansekai::http::kMaxSocketMessage);
        FUZZ_CHECK(frame.payload.size() < frame.consumed);

        // A control frame is short and never split
        if (frame.opcode == Opcode::Close || frame.opcode == Opcode::Ping || frame.opcode == Opcode::Pong)
        {
            FUZZ_CHECK(frame.payload.size() <= 125 && frame.last);
        }

        // What the server sends back has to come out of the same bytes, the frame of a server has no mask
        std::string echo = ansekai::http::make_frame(frame.opcode, frame.payload);

        FUZZ_CHECK(echo.size() >= frame.payload.size() + 2);
        FUZZ_CHECK(echo.ends_with(frame.payload));

        data.remove_prefix(frame.consumed);
    }

    return 0;
}
