/*
 * KCAN Controller kRPC protobuf wire helpers.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace krpc {

inline void append_varint(std::vector<std::uint8_t>& data,
                          std::uint64_t value) {
    do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if (value != 0) {
            byte |= 0x80;
        }
        data.push_back(byte);
    } while (value != 0);
}

inline std::vector<std::uint8_t> encode_varint(std::uint64_t value) {
    std::vector<std::uint8_t> result;
    append_varint(result, value);
    return result;
}

inline void append_u32(std::vector<std::uint8_t>& data,
                       std::uint32_t value) {
    for (std::uint8_t i = 0; i < 4; ++i) {
        data.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }
}

inline void append_key(std::vector<std::uint8_t>& data,
                       std::uint32_t field,
                       std::uint32_t wire_type) {
    append_varint(data,
                  (static_cast<std::uint64_t>(field) << 3) | wire_type);
}

inline void append_bytes(std::vector<std::uint8_t>& data,
                         std::uint32_t field,
                         const std::uint8_t* value,
                         std::size_t length) {
    append_key(data, field, 2);
    append_varint(data, length);
    data.insert(data.end(), value, value + length);
}

inline void append_bytes(std::vector<std::uint8_t>& data,
                         std::uint32_t field,
                         const std::vector<std::uint8_t>& value) {
    append_bytes(data, field, value.data(), value.size());
}

inline void append_string(std::vector<std::uint8_t>& data,
                          std::uint32_t field,
                          const char* value) {
    append_bytes(data, field,
                 reinterpret_cast<const std::uint8_t*>(value),
                 std::strlen(value));
}

inline void append_u32_field(std::vector<std::uint8_t>& data,
                             std::uint32_t field,
                             std::uint32_t value) {
    append_key(data, field, 0);
    append_varint(data, value);
}

inline void append_u64_field(std::vector<std::uint8_t>& data,
                             std::uint32_t field,
                             std::uint64_t value) {
    append_key(data, field, 0);
    append_varint(data, value);
}

inline bool read_varint(const std::uint8_t* data,
                        std::size_t length,
                        std::size_t& position,
                        std::uint64_t& value) {
    value = 0;
    unsigned int shift = 0;
    while (position < length && shift < 64) {
        const std::uint8_t byte = data[position++];
        if (shift == 63 && byte > 1) {
            return false;
        }
        value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            return true;
        }
        shift += 7;
    }
    return false;
}

inline bool read_bytes_field(const std::uint8_t* data,
                             std::size_t length,
                             std::size_t& position,
                             const std::uint8_t*& value,
                             std::size_t& value_length) {
    std::uint64_t size = 0;
    if (!read_varint(data, length, position, size) ||
        size > length - position) {
        return false;
    }
    value = data + position;
    value_length = static_cast<std::size_t>(size);
    position += value_length;
    return true;
}

inline bool skip_field(const std::uint8_t* data,
                       std::size_t length,
                       std::size_t& position,
                       std::uint32_t wire_type) {
    std::uint64_t value = 0;
    if (wire_type == 0) {
        return read_varint(data, length, position, value);
    }
    if (wire_type == 1) {
        if (position + 8 > length) return false;
        position += 8;
        return true;
    }
    if (wire_type == 2) {
        const std::uint8_t* bytes = nullptr;
        std::size_t bytes_length = 0;
        return read_bytes_field(data, length, position,
                                bytes, bytes_length);
    }
    if (wire_type == 5) {
        if (position + 4 > length) return false;
        position += 4;
        return true;
    }
    return false;
}

class FieldReader {
public:
    FieldReader(const std::uint8_t* data, std::size_t length)
        : data_(data), length_(length), position_(0), failed_(false) {}

    bool next(std::uint32_t& field, std::uint32_t& wire_type) {
        if (position_ >= length_) {
            return false;
        }
        std::uint64_t key = 0;
        if (!krpc::read_varint(data_, length_, position_, key)) {
            failed_ = true;
            return false;
        }
        field = static_cast<std::uint32_t>(key >> 3);
        wire_type = static_cast<std::uint32_t>(key & 7);
        return true;
    }

    bool read_bytes(const std::uint8_t*& value,
                    std::size_t& value_length) {
        if (!read_bytes_field(data_, length_, position_,
                               value, value_length)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    bool read_varint(std::uint64_t& value) {
        if (!krpc::read_varint(data_, length_, position_, value)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    bool skip(std::uint32_t wire_type) {
        if (!skip_field(data_, length_, position_, wire_type)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    bool done() const { return !failed_ && position_ == length_; }
    bool valid() const { return !failed_ && position_ <= length_; }
    bool failed() const { return failed_; }
    std::size_t position() const { return position_; }

private:
    const std::uint8_t* data_;
    std::size_t length_;
    std::size_t position_;
    bool failed_;
};

}  // namespace krpc
