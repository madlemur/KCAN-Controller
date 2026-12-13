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

/// Appends an unsigned protobuf varint to data.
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

/// Returns value encoded as an unsigned protobuf varint.
inline std::vector<std::uint8_t> encode_varint(std::uint64_t value) {
    std::vector<std::uint8_t> result;
    append_varint(result, value);
    return result;
}

/// Appends value as four little-endian bytes.
inline void append_u32(std::vector<std::uint8_t>& data,
                       std::uint32_t value) {
    for (std::uint8_t i = 0; i < 4; ++i) {
        data.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }
}

/// Appends a protobuf field key; field and wire_type are not validated.
inline void append_key(std::vector<std::uint8_t>& data,
                       std::uint32_t field,
                       std::uint32_t wire_type) {
    append_varint(data,
                  (static_cast<std::uint64_t>(field) << 3) | wire_type);
}

/// Appends a length-delimited field from length readable bytes at value.
inline void append_bytes(std::vector<std::uint8_t>& data,
                         std::uint32_t field,
                         const std::uint8_t* value,
                         std::size_t length) {
    append_key(data, field, 2);
    append_varint(data, length);
    data.insert(data.end(), value, value + length);
}

/// Appends a length-delimited field containing value.
inline void append_bytes(std::vector<std::uint8_t>& data,
                         std::uint32_t field,
                         const std::vector<std::uint8_t>& value) {
    append_bytes(data, field, value.data(), value.size());
}

/// Appends the bytes of a null-terminated string as a length-delimited field.
inline void append_string(std::vector<std::uint8_t>& data,
                          std::uint32_t field,
                          const char* value) {
    append_bytes(data, field,
                 reinterpret_cast<const std::uint8_t*>(value),
                 std::strlen(value));
}

/// Appends a 32-bit value as a protobuf varint field.
inline void append_u32_field(std::vector<std::uint8_t>& data,
                             std::uint32_t field,
                             std::uint32_t value) {
    append_key(data, field, 0);
    append_varint(data, value);
}

/// Appends a 64-bit value as a protobuf varint field.
inline void append_u64_field(std::vector<std::uint8_t>& data,
                             std::uint32_t field,
                             std::uint64_t value) {
    append_key(data, field, 0);
    append_varint(data, value);
}

/// Decodes a varint from position, advancing position and updating value.
/// On truncated or overflowing input, returns false after consuming available
/// bytes; value may contain a partially decoded result.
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

/// Reads a length-delimited field and advances position past its payload.
/// On failure, the length prefix may already have advanced position; output
/// pointer and length are only set on success.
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

/// Skips a protobuf value of wire type 0, 1, 2, or 5.
/// Returns false for unsupported or incomplete values; position may advance
/// on failure when reading a varint or length prefix.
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
    /// Reads from the supplied buffer, which must remain valid for this reader.
    FieldReader(const std::uint8_t* data, std::size_t length)
        : data_(data), length_(length), position_(0), failed_(false) {}

    /// Reads the next field key; returns false at end or on an invalid varint.
    /// A malformed key sets the persistent failure flag.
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

    /// Reads a length-delimited value as a view into the input, flagging errors.
    bool read_bytes(const std::uint8_t*& value,
                    std::size_t& value_length) {
        if (!read_bytes_field(data_, length_, position_,
                               value, value_length)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    /// Reads a varint value, flagging malformed or truncated input.
    bool read_varint(std::uint64_t& value) {
        if (!krpc::read_varint(data_, length_, position_, value)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    /// Skips a value of the given wire type, flagging unsupported or invalid input.
    bool skip(std::uint32_t wire_type) {
        if (!skip_field(data_, length_, position_, wire_type)) {
            failed_ = true;
            return false;
        }
        return true;
    }

    /// Reports whether all input was consumed without a recorded failure.
    bool done() const { return !failed_ && position_ == length_; }
    /// Reports whether no failure was recorded and the cursor is in bounds.
    bool valid() const { return !failed_ && position_ <= length_; }
    /// Reports whether an earlier read or skip failed.
    bool failed() const { return failed_; }
    /// Returns the current input cursor.
    std::size_t position() const { return position_; }

private:
    const std::uint8_t* data_;
    std::size_t length_;
    std::size_t position_;
    bool failed_;
};

}  // namespace krpc
