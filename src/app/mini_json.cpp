/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "mini_json.h"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

namespace app::mini_json {
namespace {

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

void append_utf8(std::string& output, std::uint32_t codepoint) {
    if ((codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
        codepoint = 0xFFFD;
    }
    if (codepoint <= 0x7F) {
        output.push_back(static_cast<char>(codepoint));
    }
    else if (codepoint <= 0x7FF) {
        output.push_back(static_cast<char>(0xC0 | ((codepoint >> 6) & 0x1F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    else if (codepoint <= 0xFFFF) {
        output.push_back(static_cast<char>(0xE0 | ((codepoint >> 12) & 0x0F)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    else {
        output.push_back(static_cast<char>(0xF0 | ((codepoint >> 18) & 0x07)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Value> parse() {
        skip_whitespace();
        auto value = parse_value();
        if (!value) {
            return std::nullopt;
        }
        skip_whitespace();
        if (pos_ != text_.size()) {
            return std::nullopt;
        }
        return value;
    }

private:
    void skip_whitespace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\n' ||
                text_[pos_] == '\r' || text_[pos_] == '\t')) {
            ++pos_;
        }
    }

    bool consume(char expected) {
        if (pos_ >= text_.size() || text_[pos_] != expected) {
            return false;
        }
        ++pos_;
        return true;
    }

    std::optional<Value> parse_value() {
        skip_whitespace();
        if (pos_ >= text_.size()) {
            return std::nullopt;
        }
        const char ch = text_[pos_];
        if (ch == '"') {
            auto str = parse_string();
            if (!str) {
                return std::nullopt;
            }
            Value value;
            value.type = Value::Type::String;
            value.string = std::move(*str);
            return value;
        }
        if (ch == '{') {
            return parse_object();
        }
        if (ch == '[') {
            return parse_array();
        }
        if (ch == 't' && text_.substr(pos_, 4) == "true") {
            pos_ += 4;
            Value value;
            value.type = Value::Type::Bool;
            value.boolean = true;
            return value;
        }
        if (ch == 'f' && text_.substr(pos_, 5) == "false") {
            pos_ += 5;
            Value value;
            value.type = Value::Type::Bool;
            value.boolean = false;
            return value;
        }
        if (ch == 'n' && text_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return Value{};
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            return parse_number();
        }
        return std::nullopt;
    }

    std::optional<std::string> parse_string() {
        if (!consume('"')) {
            return std::nullopt;
        }
        std::string output;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_++];
            if (ch == '"') {
                return output;
            }
            if (ch != '\\') {
                output.push_back(ch);
                continue;
            }
            if (pos_ >= text_.size()) {
                return std::nullopt;
            }
            const char escaped = text_[pos_++];
            switch (escaped) {
                case '"': output.push_back('"'); break;
                case '\\': output.push_back('\\'); break;
                case '/': output.push_back('/'); break;
                case 'b': output.push_back('\b'); break;
                case 'f': output.push_back('\f'); break;
                case 'n': output.push_back('\n'); break;
                case 'r': output.push_back('\r'); break;
                case 't': output.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) {
                        return std::nullopt;
                    }
                    std::uint32_t codepoint = 0;
                    for (int i = 0; i < 4; ++i) {
                        const int digit = hex_digit(text_[pos_++]);
                        if (digit < 0) {
                            return std::nullopt;
                        }
                        codepoint = (codepoint << 4) | static_cast<std::uint32_t>(digit);
                    }
                    if (codepoint >= 0xD800 && codepoint <= 0xDBFF &&
                        pos_ + 6 <= text_.size() && text_[pos_] == '\\' &&
                        text_[pos_ + 1] == 'u') {
                        std::uint32_t low = 0;
                        bool valid = true;
                        std::size_t lookahead = pos_ + 2;
                        for (int i = 0; i < 4; ++i) {
                            const int digit = hex_digit(text_[lookahead++]);
                            if (digit < 0) {
                                valid = false;
                                break;
                            }
                            low = (low << 4) | static_cast<std::uint32_t>(digit);
                        }
                        if (valid && low >= 0xDC00 && low <= 0xDFFF) {
                            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
                            pos_ = lookahead;
                        }
                    }
                    append_utf8(output, codepoint);
                    break;
                }
                default:
                    output.push_back(escaped);
                    break;
            }
        }
        return std::nullopt;
    }

    std::optional<Value> parse_number() {
        const std::size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') {
            ++pos_;
        }
        bool digits = false;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            digits = true;
            ++pos_;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                digits = true;
                ++pos_;
            }
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            bool exponent_digits = false;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                exponent_digits = true;
                ++pos_;
            }
            if (!exponent_digits) {
                return std::nullopt;
            }
        }
        if (!digits) {
            return std::nullopt;
        }
        const std::string number_text(text_.substr(start, pos_ - start));
        char* end = nullptr;
        const double value = std::strtod(number_text.c_str(), &end);
        if (end == number_text.c_str() || *end != '\0' || !std::isfinite(value)) {
            return std::nullopt;
        }
        Value result;
        result.type = Value::Type::Number;
        result.number = value;
        return result;
    }

    std::optional<Value> parse_array() {
        if (!consume('[')) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Array;
        skip_whitespace();
        if (consume(']')) {
            return value;
        }
        while (true) {
            auto element = parse_value();
            if (!element) {
                return std::nullopt;
            }
            value.array.push_back(std::move(*element));
            skip_whitespace();
            if (consume(',')) {
                continue;
            }
            if (consume(']')) {
                return value;
            }
            return std::nullopt;
        }
    }

    std::optional<Value> parse_object() {
        if (!consume('{')) {
            return std::nullopt;
        }
        Value value;
        value.type = Value::Type::Object;
        skip_whitespace();
        if (consume('}')) {
            return value;
        }
        while (true) {
            skip_whitespace();
            auto key = parse_string();
            if (!key) {
                return std::nullopt;
            }
            skip_whitespace();
            if (!consume(':')) {
                return std::nullopt;
            }
            auto element = parse_value();
            if (!element) {
                return std::nullopt;
            }
            value.object.emplace(std::move(*key), std::move(*element));
            skip_whitespace();
            if (consume(',')) {
                continue;
            }
            if (consume('}')) {
                return value;
            }
            return std::nullopt;
        }
    }

    std::string_view text_;
    std::size_t pos_{0};
};

} // namespace

const Value* Value::find(std::string_view key) const {
    if (type != Type::Object) {
        return nullptr;
    }
    const auto it = object.find(std::string(key));
    return it == object.end() ? nullptr : &it->second;
}

const Value* Value::at(std::size_t index) const {
    if (type != Type::Array || index >= array.size()) {
        return nullptr;
    }
    return &array[index];
}

std::string Value::as_string(std::string_view fallback) const {
    return type == Type::String ? string : std::string(fallback);
}

double Value::as_number(double fallback) const {
    return type == Type::Number ? number : fallback;
}

bool Value::as_bool(bool fallback) const {
    return type == Type::Bool ? boolean : fallback;
}

std::optional<Value> parse(std::string_view text) {
    Parser parser(text);
    return parser.parse();
}

} // namespace app::mini_json
