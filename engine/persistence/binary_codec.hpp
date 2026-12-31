#ifndef ENGINE_PERSISTENCE_BINARY_CODEC_HPP
#define ENGINE_PERSISTENCE_BINARY_CODEC_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace engine::persistence {

/// Escritor binario determinista en orden little-endian para snapshots de subsistemas.
class BinaryWriter {
public:
    explicit BinaryWriter(std::vector<std::uint8_t>& buf) noexcept : buf_(buf) {}

    void write_u8(std::uint8_t v) { buf_.push_back(v); }
    void write_bool(bool v) { buf_.push_back(v ? 1U : 0U); }

    void write_u16(std::uint16_t v) {
        buf_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
        buf_.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    }

    void write_u32(std::uint32_t v) {
        buf_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
        buf_.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
        buf_.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
        buf_.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
    }

    void write_i32(std::int32_t v) {
        std::uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        write_u32(raw);
    }

    void write_u64(std::uint64_t v) {
        for (unsigned int i = 0; i < 8U; ++i) {
            buf_.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFULL));
        }
    }

    void write_i64(std::int64_t v) {
        std::uint64_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        write_u64(raw);
    }

    void write_f32(float v) {
        std::uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        write_u32(raw);
    }

    void write_f64(double v) {
        std::uint64_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        write_u64(raw);
    }

    void write_bytes(const void* data, std::size_t len) {
        if (len == 0U || data == nullptr) return;
        const auto* ptr = static_cast<const std::uint8_t*>(data);
        buf_.insert(buf_.end(), ptr, ptr + len);
    }

    void write_fixed_cstr(const char* src, std::size_t cap) {
        if (cap == 0U) return;
        std::size_t n = 0U;
        if (src != nullptr) {
            while (n < cap && src[n] != '\0') {
                ++n;
            }
        }
        write_bytes(src, n);
        for (std::size_t i = n; i < cap; ++i) {
            buf_.push_back(0U);
        }
    }

    void write_str(const std::string& s) {
        const std::size_t n = (s.size() > 65535U) ? 65535U : s.size();
        write_u16(static_cast<std::uint16_t>(n));
        if (n > 0U) {
            buf_.insert(buf_.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
        }
    }

    std::size_t size() const noexcept { return buf_.size(); }

private:
    std::vector<std::uint8_t>& buf_;
};

/// Lector binario little-endian con validación estricta de límites y sin undefined behavior.
class BinaryReader {
public:
    BinaryReader(const std::uint8_t* data, std::size_t size) noexcept
        : data_(data), size_(size), pos_(0U) {}

    std::size_t pos() const noexcept { return pos_; }
    std::size_t remaining() const noexcept { return (pos_ <= size_) ? (size_ - pos_) : 0U; }

    bool skip(std::size_t n) noexcept {
        if (remaining() < n) return false;
        pos_ += n;
        return true;
    }

    bool read_u8(std::uint8_t& out) noexcept {
        if (remaining() < 1U) return false;
        out = data_[pos_++];
        return true;
    }

    bool read_bool(bool& out) noexcept {
        std::uint8_t v = 0;
        if (!read_u8(v)) return false;
        out = (v != 0U);
        return true;
    }

    bool read_u16(std::uint16_t& out) noexcept {
        if (remaining() < 2U) return false;
        out = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(data_[pos_]) |
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(data_[pos_ + 1U]) << 8U));
        pos_ += 2U;
        return true;
    }

    bool read_u32(std::uint32_t& out) noexcept {
        if (remaining() < 4U) return false;
        out = static_cast<std::uint32_t>(data_[pos_]) |
              (static_cast<std::uint32_t>(data_[pos_ + 1U]) << 8U) |
              (static_cast<std::uint32_t>(data_[pos_ + 2U]) << 16U) |
              (static_cast<std::uint32_t>(data_[pos_ + 3U]) << 24U);
        pos_ += 4U;
        return true;
    }

    bool read_i32(std::int32_t& out) noexcept {
        std::uint32_t raw = 0;
        if (!read_u32(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_u64(std::uint64_t& out) noexcept {
        if (remaining() < 8U) return false;
        out = 0ULL;
        for (unsigned int i = 0; i < 8U; ++i) {
            out |= (static_cast<std::uint64_t>(data_[pos_ + i]) << (i * 8U));
        }
        pos_ += 8U;
        return true;
    }

    bool read_i64(std::int64_t& out) noexcept {
        std::uint64_t raw = 0;
        if (!read_u64(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_f32(float& out) noexcept {
        std::uint32_t raw = 0;
        if (!read_u32(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_f64(double& out) noexcept {
        std::uint64_t raw = 0;
        if (!read_u64(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_bytes(void* dst, std::size_t len) noexcept {
        if (remaining() < len) return false;
        if (len > 0U && dst != nullptr) {
            std::memcpy(dst, data_ + pos_, len);
        }
        pos_ += len;
        return true;
    }

    bool read_fixed_cstr(char* dst, std::size_t cap) noexcept {
        if (cap == 0U) return true;
        if (remaining() < cap) return false;
        if (dst != nullptr) {
            std::memcpy(dst, data_ + pos_, cap);
            dst[cap - 1U] = '\0';
        }
        pos_ += cap;
        return true;
    }

    bool read_str(std::string& out, std::size_t max_len = 65535U) {
        std::uint16_t len = 0;
        if (!read_u16(len) || len > max_len || remaining() < len) return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), static_cast<std::size_t>(len));
        pos_ += len;
        return true;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t pos_ = 0;
};

} // namespace engine::persistence

#endif // ENGINE_PERSISTENCE_BINARY_CODEC_HPP
