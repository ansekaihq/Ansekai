#include "ansekai/http/file_stream.hpp"

#include "ansekai/core/thread_pool.hpp"

#include "tsunagi/tsunagi.hpp"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <functional>
#include <string_view>
#include <system_error>
#include <utility>

using ansekai::http::Exchange;
using ansekai::http::Response;
using ansekai::http::StreamContext;

/**
 * Constants
 */
constexpr std::size_t kPieceBytes = 256 * 1024;

namespace
{
    // A file read in pieces on the thread pool, the loop only sends them
    class FileStream : public Exchange, public std::enable_shared_from_this<FileStream>
    {
    public:
        FileStream(StreamContext context, const std::filesystem::path &path, uint64_t size, std::string content_type, std::shared_ptr<void> held)
            : context_(context), size_(size), content_type_(std::move(content_type)), held_(std::move(held)), file_(path, std::ios::binary)
        {
        }

        bool open() const
        {
            return file_.is_open();
        }

        void finish(std::function<void(Response)> answer) override
        {
            answer({.content_type = content_type_, .length = size_});
        }

        void read(std::function<void(std::string_view)> piece) override
        {
            bool accepted = context_.blocking.submit([returning = ansekai::http::Returning(context_.jobs), self = shared_from_this(), piece]
            {
                auto bytes = std::make_shared<std::string>(kPieceBytes, '\0');
                self->file_.read(bytes->data(), static_cast<std::streamsize>(bytes->size()));
                bytes->resize(static_cast<std::size_t>(std::max<std::streamsize>(0, self->file_.gcount())));

                // An empty piece closes the connection, a file that ended early is a broken answer
                self->context_.loop.post([bytes, piece] { piece(*bytes); });
            });

            if (!accepted)
            {
                piece({});
            }
        }

    private:
        StreamContext context_;
        uint64_t size_;
        std::string content_type_;
        std::shared_ptr<void> held_;
        std::ifstream file_;
    };
} // namespace

/**
 * Answer with a file of this machine
 */
std::shared_ptr<Exchange> ansekai::http::stream_file(StreamContext context, const std::filesystem::path &path, std::string content_type, std::shared_ptr<void> held)
{
    std::error_code error;

    if (!std::filesystem::is_regular_file(path, error))
    {
        return nullptr;
    }

    uint64_t size = std::filesystem::file_size(path, error);

    if (error)
    {
        return nullptr;
    }

    auto stream = std::make_shared<FileStream>(context, path, size, std::move(content_type), std::move(held));

    return stream->open() ? stream : nullptr;
}
