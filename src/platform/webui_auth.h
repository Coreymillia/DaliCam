/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace platform::webui::auth {
namespace detail {

inline std::uint32_t rotr(std::uint32_t value, std::uint32_t bits) {
    return (value >> bits) | (value << (32U - bits));
}

inline std::uint32_t load_be32(const std::uint8_t* data) {
    return (static_cast<std::uint32_t>(data[0]) << 24U) |
           (static_cast<std::uint32_t>(data[1]) << 16U) |
           (static_cast<std::uint32_t>(data[2]) << 8U) |
           static_cast<std::uint32_t>(data[3]);
}

inline void store_be32(std::uint8_t* data, std::uint32_t value) {
    data[0] = static_cast<std::uint8_t>((value >> 24U) & 0xFFU);
    data[1] = static_cast<std::uint8_t>((value >> 16U) & 0xFFU);
    data[2] = static_cast<std::uint8_t>((value >> 8U) & 0xFFU);
    data[3] = static_cast<std::uint8_t>(value & 0xFFU);
}

class Sha256 {
public:
    Sha256()
        : state_{0x6a09e667U,
                 0xbb67ae85U,
                 0x3c6ef372U,
                 0xa54ff53aU,
                 0x510e527fU,
                 0x9b05688cU,
                 0x1f83d9abU,
                 0x5be0cd19U} {}

    void update(const std::uint8_t* data, std::size_t size) {
        for (std::size_t index = 0; index < size; ++index) {
            buffer_[buffer_size_++] = data[index];
            if (buffer_size_ == 64) {
                transform(buffer_.data());
                bit_length_ += 512;
                buffer_size_ = 0;
            }
        }
    }

    std::array<std::uint8_t, 32> finish() {
        const std::uint64_t total_bits =
            bit_length_ + static_cast<std::uint64_t>(buffer_size_) * 8U;
        buffer_[buffer_size_++] = 0x80U;
        if (buffer_size_ > 56) {
            while (buffer_size_ < 64) {
                buffer_[buffer_size_++] = 0;
            }
            transform(buffer_.data());
            buffer_size_ = 0;
        }
        while (buffer_size_ < 56) {
            buffer_[buffer_size_++] = 0;
        }
        for (int i = 0; i < 8; ++i) {
            buffer_[56 + i] = static_cast<std::uint8_t>(total_bits >> (56 - i * 8));
        }
        transform(buffer_.data());

        std::array<std::uint8_t, 32> output{};
        for (std::size_t i = 0; i < state_.size(); ++i) {
            store_be32(output.data() + i * 4, state_[i]);
        }
        return output;
    }

private:
    void transform(const std::uint8_t* block) {
        static constexpr std::array<std::uint32_t, 64> k = {
            0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
            0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
            0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
            0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
            0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
            0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
            0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
            0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
            0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
            0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
            0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
            0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
            0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
            0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
            0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
            0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = load_be32(block + i * 4);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];

        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffer_size_{0};
    std::uint64_t bit_length_{0};
};

} // namespace detail

inline std::array<std::uint8_t, 32> sha256(std::string_view data) {
    detail::Sha256 context;
    context.update(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    return context.finish();
}

inline std::string hex_encode(const std::uint8_t* data, std::size_t size) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string output;
    output.reserve(size * 2);
    for (std::size_t index = 0; index < size; ++index) {
        output.push_back(kHex[(data[index] >> 4U) & 0x0FU]);
        output.push_back(kHex[data[index] & 0x0FU]);
    }
    return output;
}

inline std::string password_hash(std::string_view salt, std::string_view password) {
    constexpr int kIterations = 10000;
    std::string material;
    material.reserve(salt.size() + 1 + password.size());
    material.append(salt);
    material.push_back(':');
    material.append(password);
    auto digest = sha256(material);
    for (int iteration = 1; iteration < kIterations; ++iteration) {
        std::string next;
        next.reserve(digest.size() + salt.size());
        next.append(reinterpret_cast<const char*>(digest.data()), digest.size());
        next.append(salt);
        digest = sha256(next);
    }
    return hex_encode(digest.data(), digest.size());
}

inline std::string random_hex(std::size_t bytes) {
    std::vector<std::uint8_t> data(bytes);
    bool filled = false;
#if !defined(_WIN32)
    std::ifstream urandom("/dev/urandom", std::ios::binary);
    if (urandom) {
        urandom.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        filled = urandom.gcount() == static_cast<std::streamsize>(data.size());
    }
#endif
    if (!filled) {
        std::random_device random_device;
        for (auto& byte : data) {
            byte = static_cast<std::uint8_t>(random_device() & 0xFFU);
        }
    }
    return hex_encode(data.data(), data.size());
}

inline bool constant_time_equal(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        difference |= static_cast<unsigned char>(left[index]) ^
                      static_cast<unsigned char>(right[index]);
    }
    return difference == 0;
}

inline bool verify_password(std::string_view salt,
                            std::string_view stored_hash,
                            std::string_view candidate) {
    if (candidate.size() > 128) {
        return false;
    }
    if (stored_hash.empty()) {
        return constant_time_equal(candidate, "dali");
    }
    if (salt.empty()) {
        return false;
    }
    return constant_time_equal(password_hash(salt, candidate), stored_hash);
}

} // namespace platform::webui::auth
