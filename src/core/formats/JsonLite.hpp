// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace utau::core::json {

/// A JSON value. Objects keep their keys in order of name; a missing key reads as null.
struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::map<std::string, Value> object;

    bool isNull() const { return kind == Kind::Null; }
    bool isArray() const { return kind == Kind::Array; }
    bool isObject() const { return kind == Kind::Object; }
    /// The member `key`, or a null value when it is not there or this is not an object.
    const Value& operator[](const std::string& key) const;
    /// The item `i`, or a null value when out of range.
    const Value& at(size_t i) const;
    double numberOr(double fallback) const { return kind == Kind::Number ? number : fallback; }
    std::string stringOr(const std::string& fallback) const { return kind == Kind::String ? string : fallback; }
    bool boolOr(bool fallback) const { return kind == Kind::Bool ? boolean : fallback; }
    bool operator==(const Value&) const = default;
};

/// Parses a whole JSON document. False, with a message, when it is not valid JSON.
bool parse(const std::string& text, Value& out, std::string& error);

/// A string as a JSON literal, quotes included.
std::string quoted(const std::string& s);
/// A number that reads back as the same one, always with a dot. 0 for what JSON cannot say (NaN, infinite).
std::string numberText(double v);
/// The value as JSON text on several lines, those after the first `indent` spaces in.
std::string dump(const Value& v, int indent = 0);

// Values to put in an object that will be written.
inline Value of(bool v) { Value out; out.kind = Value::Kind::Bool; out.boolean = v; return out; }
inline Value of(double v) { Value out; out.kind = Value::Kind::Number; out.number = v; return out; }
inline Value of(int v) { return of(static_cast<double>(v)); }
inline Value of(std::string v) { Value out; out.kind = Value::Kind::String; out.string = std::move(v); return out; }
inline Value of(const char* v) { return of(std::string(v)); }

} // namespace utau::core::json
