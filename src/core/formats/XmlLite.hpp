// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace utau::core::xml {

/// An element: its name, attributes, the text directly inside it and its child elements.
struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::string text;
    std::vector<std::unique_ptr<Element>> children;

    /// The first child with this name, or null.
    const Element* child(const std::string& childName) const;
    /// All children with this name.
    std::vector<const Element*> childrenNamed(const std::string& childName) const;
    /// The text of the first child with this name, or `fallback`.
    std::string childText(const std::string& childName, const std::string& fallback = {}) const;
    /// The value of an attribute, or `fallback`.
    std::string attribute(const std::string& attrName, const std::string& fallback = {}) const;
};

/// Parses an XML document and returns its root element. Comments, processing instructions and
/// the DOCTYPE are skipped; the five predefined entities and numeric references are decoded.
std::unique_ptr<Element> parse(const std::string& text, std::string& error);

} // namespace utau::core::xml
