// SOME/IP payload (de)serialization per AUTOSAR PRS SOME/IP Protocol:
//  - all multi-byte values are big endian (network byte order)
//  - float32 is IEEE 754 binary32
//  - dynamic arrays carry a 32-bit length field holding the array size in BYTES
//  - structs are serialized member by member with no padding and no length field
//  - bool is one byte (0x00 / 0x01)
#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

namespace ara::com::someip {

using Bytes = std::vector<std::uint8_t>;

class Writer final {
public:
    void WriteU8(std::uint8_t v) { buffer_.push_back(v); }
    void WriteBool(bool v) { WriteU8(v ? 1U : 0U); }
    void WriteU16(std::uint16_t v) { WriteBigEndian(v); }
    void WriteU32(std::uint32_t v) { WriteBigEndian(v); }
    void WriteU64(std::uint64_t v) { WriteBigEndian(v); }
    void WriteF32(float v) {
        static_assert(sizeof(float) == sizeof(std::uint32_t));
        std::uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof raw);
        WriteU32(raw);
    }

    // Writes a dynamic array: 32-bit byte-length field, then the elements.
    template <typename T, typename ElementWriter>
    void WriteArray(const std::vector<T>& items, ElementWriter&& write_element) {
        const std::size_t length_pos = buffer_.size();
        WriteU32(0);  // placeholder
        const std::size_t start = buffer_.size();
        for (const auto& item : items) write_element(*this, item);
        const auto length = static_cast<std::uint32_t>(buffer_.size() - start);
        for (int i = 0; i < 4; ++i) {
            buffer_[length_pos + i] = static_cast<std::uint8_t>(length >> (24 - 8 * i));
        }
    }

    const Bytes& Data() const noexcept { return buffer_; }
    Bytes Take() noexcept { return std::move(buffer_); }

private:
    template <typename T>
    void WriteBigEndian(T v) {
        static_assert(std::is_unsigned_v<T>);
        for (int shift = (sizeof(T) - 1) * 8; shift >= 0; shift -= 8) {
            buffer_.push_back(static_cast<std::uint8_t>(v >> shift));
        }
    }

    Bytes buffer_;
};

class Reader final {
public:
    Reader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}
    explicit Reader(const Bytes& bytes) : Reader(bytes.data(), bytes.size()) {}

    bool Ok() const noexcept { return ok_; }
    bool AtEnd() const noexcept { return pos_ == size_; }

    std::uint8_t ReadU8() { return ReadBigEndian<std::uint8_t>(); }
    bool ReadBool() { return ReadU8() != 0U; }
    std::uint16_t ReadU16() { return ReadBigEndian<std::uint16_t>(); }
    std::uint32_t ReadU32() { return ReadBigEndian<std::uint32_t>(); }
    std::uint64_t ReadU64() { return ReadBigEndian<std::uint64_t>(); }
    float ReadF32() {
        const std::uint32_t raw = ReadU32();
        float v = 0.0F;
        std::memcpy(&v, &raw, sizeof v);
        return v;
    }

    template <typename T, typename ElementReader>
    std::vector<T> ReadArray(ElementReader&& read_element) {
        std::vector<T> items;
        const std::uint32_t length = ReadU32();
        if (!ok_ || length > size_ - pos_) {
            ok_ = false;
            return items;
        }
        const std::size_t end = pos_ + length;
        while (ok_ && pos_ < end) items.push_back(read_element(*this));
        if (pos_ != end) ok_ = false;
        return items;
    }

private:
    template <typename T>
    T ReadBigEndian() {
        if (!ok_ || size_ - pos_ < sizeof(T)) {
            ok_ = false;
            return T{};
        }
        T v = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) v = static_cast<T>((v << 8) | data_[pos_ + i]);
        pos_ += sizeof(T);
        return v;
    }

    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

}  // namespace ara::com::someip
