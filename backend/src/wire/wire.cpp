#include "ansekai/wire/wire.hpp"

#include <bit>
#include <cmath>
#include <cstring>

/**
 * Usings
 */
using ansekai::wire::Reader;
using ansekai::wire::Tag;
using ansekai::wire::Writer;

/**
 * Constants
 */
constexpr double kMaxWhole = 9007199254740992.0; // 2^53, above it a number isn't exact anymore
constexpr std::size_t kMaxCount = 1 << 20;       // Items of one list or map, more is a broken packet

namespace
{
    uint64_t zigzag(int64_t value)
    {
        return (static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value >> 63);
    }

    int64_t unzigzag(uint64_t value)
    {
        return static_cast<int64_t>(value >> 1) ^ -static_cast<int64_t>(value & 1);
    }

    // Text as JSON has to be UTF-8, nlohmann throws when it writes anything else: no overlong forms, no surrogates, nothing above U+10FFFF
    bool utf8(std::string_view text)
    {
        for (std::size_t index = 0; index < text.size();)
        {
            auto byte = static_cast<unsigned char>(text[index]);
            std::size_t size = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : (byte >> 3) == 0x1E ? 4 : 0;

            if (size == 0 || text.size() - index < size)
            {
                return false;
            }

            uint32_t point = size == 1 ? byte : byte & (0x7F >> size);

            for (std::size_t next = 1; next < size; next++)
            {
                auto part = static_cast<unsigned char>(text[index + next]);

                if ((part & 0xC0) != 0x80)
                {
                    return false;
                }

                point = (point << 6) | (part & 0x3F);
            }

            constexpr uint32_t kSmallest[] = {0, 0, 0x80, 0x800, 0x10000};

            if (point < kSmallest[size] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF))
            {
                return false;
            }

            index += size;
        }

        return true;
    }
} // namespace

void Writer::byte(uint8_t value)
{
    out_.push_back(static_cast<char>(value));
}

void Writer::varint(uint64_t value)
{
    while (value >= 0x80)
    {
        byte(static_cast<uint8_t>(value | 0x80));
        value >>= 7;
    }

    byte(static_cast<uint8_t>(value));
}

void Writer::f32(float value)
{
    uint32_t bits = std::bit_cast<uint32_t>(value);

    for (int index = 0; index < 4; index++)
    {
        byte(static_cast<uint8_t>(bits >> (index * 8)));
    }
}

void Writer::f64(double value)
{
    uint64_t bits = std::bit_cast<uint64_t>(value);

    for (int index = 0; index < 8; index++)
    {
        byte(static_cast<uint8_t>(bits >> (index * 8)));
    }
}

void Writer::text(std::string_view value)
{
    varint(value.size());
    out_.append(value);
}

void Writer::nil()
{
    byte(static_cast<uint8_t>(Tag::Nil));
}

void Writer::boolean(bool value)
{
    byte(static_cast<uint8_t>(value ? Tag::True : Tag::False));
}

void Writer::number(double value)
{
    if (std::isfinite(value) && std::trunc(value) == value && std::abs(value) <= kMaxWhole && !(value == 0 && std::signbit(value)))
    {
        integer(static_cast<int64_t>(value));
        return;
    }

    byte(static_cast<uint8_t>(Tag::Float));
    f64(value);
}

void Writer::integer(int64_t value)
{
    byte(static_cast<uint8_t>(Tag::Int));
    varint(zigzag(value));
}

void Writer::string(std::string_view value)
{
    byte(static_cast<uint8_t>(Tag::Text));
    text(value);
}

void Writer::vector(float x, float y, float z)
{
    byte(static_cast<uint8_t>(Tag::Vector));
    f32(x);
    f32(y);
    f32(z);
}

void Writer::list(std::size_t count)
{
    byte(static_cast<uint8_t>(Tag::List));
    varint(count);
}

void Writer::map(std::size_t count)
{
    byte(static_cast<uint8_t>(Tag::Map));
    varint(count);
}

void Writer::json(const nlohmann::json &value)
{
    switch (value.type())
    {
        case nlohmann::json::value_t::boolean:
            boolean(value.get<bool>());
            break;
        case nlohmann::json::value_t::number_integer:
            integer(value.get<int64_t>());
            break;
        case nlohmann::json::value_t::number_unsigned:
            number(static_cast<double>(value.get<uint64_t>()));
            break;
        case nlohmann::json::value_t::number_float:
            number(value.get<double>());
            break;
        case nlohmann::json::value_t::string:
            string(value.get_ref<const std::string &>());
            break;
        case nlohmann::json::value_t::array:
            list(value.size());

            for (const nlohmann::json &item : value)
            {
                json(item);
            }

            break;
        case nlohmann::json::value_t::object:
            map(value.size());

            for (const auto &[key, item] : value.items())
            {
                text(key);
                json(item);
            }

            break;
        default:
            nil();
            break;
    }
}

void Writer::raw(std::string_view bytes)
{
    out_.append(bytes);
}

bool Reader::byte(uint8_t &value)
{
    if (offset_ >= data_.size())
    {
        return false;
    }

    value = static_cast<uint8_t>(data_[offset_++]);

    return true;
}

bool Reader::varint(uint64_t &value)
{
    value = 0;

    for (int shift = 0; shift < 64; shift += 7)
    {
        uint8_t part = 0;

        if (!byte(part))
        {
            return false;
        }

        value |= static_cast<uint64_t>(part & 0x7f) << shift;

        if ((part & 0x80) == 0)
        {
            return true;
        }
    }

    return false;
}

bool Reader::f32(float &value)
{
    if (data_.size() - offset_ < 4)
    {
        return false;
    }

    uint32_t bits = 0;

    for (int index = 0; index < 4; index++)
    {
        bits |= static_cast<uint32_t>(static_cast<uint8_t>(data_[offset_++])) << (index * 8);
    }

    value = std::bit_cast<float>(bits);

    return true;
}

bool Reader::f64(double &value)
{
    if (data_.size() - offset_ < 8)
    {
        return false;
    }

    uint64_t bits = 0;

    for (int index = 0; index < 8; index++)
    {
        bits |= static_cast<uint64_t>(static_cast<uint8_t>(data_[offset_++])) << (index * 8);
    }

    value = std::bit_cast<double>(bits);

    return true;
}

bool Reader::text(std::string &value)
{
    uint64_t size = 0;

    if (!varint(size) || size > data_.size() - offset_)
    {
        return false;
    }

    value.assign(data_.substr(offset_, size));
    offset_ += size;

    return true;
}

bool Reader::json(nlohmann::json &value, int depth)
{
    uint8_t tag = 0;

    if (depth > kMaxDepth || !byte(tag))
    {
        return false;
    }

    switch (static_cast<Tag>(tag))
    {
        case Tag::Nil:
            value = nullptr;
            return true;
        case Tag::False:
            value = false;
            return true;
        case Tag::True:
            value = true;
            return true;
        case Tag::Int:
        {
            uint64_t raw = 0;

            if (!varint(raw))
            {
                return false;
            }

            value = unzigzag(raw);
            return true;
        }
        case Tag::Float:
        {
            double number = 0;

            if (!f64(number))
            {
                return false;
            }

            // JSON has no place for these, they come as null
            value = std::isfinite(number) ? nlohmann::json(number) : nlohmann::json(nullptr);
            return true;
        }
        case Tag::Text:
        {
            std::string item;

            // Bytes of a client that aren't UTF-8 make no text of JSON, they are a broken packet like a JSON message with them is
            if (!text(item) || !utf8(item))
            {
                return false;
            }

            value = std::move(item);
            return true;
        }
        case Tag::List:
        {
            uint64_t count = 0;

            if (!varint(count) || count > kMaxCount)
            {
                return false;
            }

            value = nlohmann::json::array();

            for (uint64_t index = 0; index < count; index++)
            {
                nlohmann::json item;

                if (!json(item, depth + 1))
                {
                    return false;
                }

                value.push_back(std::move(item));
            }

            return true;
        }
        case Tag::Map:
        {
            uint64_t count = 0;

            if (!varint(count) || count > kMaxCount)
            {
                return false;
            }

            value = nlohmann::json::object();

            for (uint64_t index = 0; index < count; index++)
            {
                std::string key;
                nlohmann::json item;

                if (!text(key) || !utf8(key) || !json(item, depth + 1))
                {
                    return false;
                }

                value[key] = std::move(item);
            }

            return true;
        }
        case Tag::Vector:
        {
            float x = 0;
            float y = 0;
            float z = 0;

            if (!f32(x) || !f32(y) || !f32(z))
            {
                return false;
            }

            // Like a number alone, infinity or NaN from a client never reaches the code of a room
            auto part = [](float number) { return std::isfinite(number) ? nlohmann::json(number) : nlohmann::json(nullptr); };

            value = {{"x", part(x)}, {"y", part(y)}, {"z", part(z)}};
            return true;
        }
    }

    return false;
}

bool Reader::skip(std::string_view &bytes, int depth)
{
    std::size_t start = offset_;
    uint8_t tag = 0;

    if (depth > kMaxDepth || !byte(tag))
    {
        return false;
    }

    bool good = true;
    uint64_t count = 0;
    std::string item;
    std::string_view inner;

    switch (static_cast<Tag>(tag))
    {
        case Tag::Nil:
        case Tag::False:
        case Tag::True:
            break;
        case Tag::Int:
            good = varint(count);
            break;
        case Tag::Float:
            good = data_.size() - offset_ >= 8 && (offset_ += 8, true);
            break;
        case Tag::Text:
            good = text(item);
            break;
        case Tag::Vector:
            good = data_.size() - offset_ >= 12 && (offset_ += 12, true);
            break;
        case Tag::List:
            good = varint(count) && count <= kMaxCount;

            for (uint64_t index = 0; good && index < count; index++)
            {
                good = skip(inner, depth + 1);
            }

            break;
        case Tag::Map:
            good = varint(count) && count <= kMaxCount;

            for (uint64_t index = 0; good && index < count; index++)
            {
                good = text(item) && skip(inner, depth + 1);
            }

            break;
        default:
            good = false;
            break;
    }

    bytes = data_.substr(start, offset_ - start);

    return good;
}

/**
 * A value in bytes as JSON
 */
nlohmann::json ansekai::wire::to_json(std::string_view bytes)
{
    Reader reader(bytes);
    nlohmann::json value;

    return reader.json(value) ? value : nlohmann::json(nullptr);
}
