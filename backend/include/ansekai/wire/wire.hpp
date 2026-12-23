#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>

// The binary format of rooms: smaller than JSON and a vector is twelve bytes
// A value starts with its tag, numbers are varints when they are whole, text and lists start with their length
namespace ansekai::wire
{
    enum class Tag : uint8_t
    {
        Nil = 0,
        False = 1,
        True = 2,
        Int = 3,    // Zigzag varint
        Float = 4,  // 8 bytes, little endian
        Text = 5,   // Varint length and UTF-8
        List = 6,   // Varint count and values
        Map = 7,    // Varint count, then a key without a tag and a value
        Vector = 8, // Three floats of 4 bytes, little endian
    };

    inline constexpr int kMaxDepth = 32;

    class Writer
    {
    public:
        void byte(uint8_t value);
        void varint(uint64_t value);
        void f32(float value);
        void f64(double value);
        void text(std::string_view value); // Length and bytes, no tag

        // A tagged value
        void nil();
        void boolean(bool value);
        void number(double value); // A whole number goes as a varint
        void integer(int64_t value);
        void string(std::string_view value);
        void vector(float x, float y, float z);
        void list(std::size_t count);
        void map(std::size_t count);
        void json(const nlohmann::json &value);

        // Bytes of a value that was written before, like one kept in the state of a room
        void raw(std::string_view bytes);

        const std::string &bytes() const
        {
            return out_;
        }

        std::string take()
        {
            return std::move(out_);
        }

    private:
        std::string out_;
    };

    class Reader
    {
    public:
        explicit Reader(std::string_view data) : data_(data)
        {
        }

        bool byte(uint8_t &value);
        bool varint(uint64_t &value);
        bool f32(float &value);
        bool f64(double &value);
        bool text(std::string &value);

        // A whole value as JSON, a vector becomes {"x", "y", "z"}, false when the bytes are broken
        bool json(nlohmann::json &value, int depth = 0);

        // Step over one value and give its bytes, false when they are broken
        bool skip(std::string_view &bytes, int depth = 0);

        bool done() const
        {
            return offset_ == data_.size();
        }

        std::size_t offset() const
        {
            return offset_;
        }

    private:
        std::string_view data_;
        std::size_t offset_ = 0;
    };

    // A value in bytes as JSON, null when they are broken
    nlohmann::json to_json(std::string_view bytes);

    // Text as JSON has to be UTF-8, nlohmann throws when it writes anything else: no overlong forms, no surrogates, nothing above U+10FFFF
    bool utf8(std::string_view text);
} // namespace ansekai::wire
