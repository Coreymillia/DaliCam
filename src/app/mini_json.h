/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace app::mini_json {

struct Value {
    enum class Type {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    Type type{Type::Null};
    bool boolean{false};
    double number{0.0};
    std::string string;
    std::vector<Value> array;
    std::map<std::string, Value> object;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    const Value* find(std::string_view key) const;
    const Value* at(std::size_t index) const;
    std::string as_string(std::string_view fallback = {}) const;
    double as_number(double fallback = 0.0) const;
    bool as_bool(bool fallback = false) const;
};

std::optional<Value> parse(std::string_view text);

} // namespace app::mini_json
