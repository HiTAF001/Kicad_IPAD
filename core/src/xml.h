/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * A small XML reader for the files other CAD tools write (Eagle 6+): elements, attributes and
 * character data in a tree. No DTD validation, no namespaces; entities are the five
 * predefined ones plus numeric character references.
 */
#ifndef NETLOOM_XML_H
#define NETLOOM_XML_H

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace kp
{

struct XmlNode
{
    std::string                                      name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XmlNode>                             children; ///< child elements in file order
    std::string                                      text;     ///< character data directly inside
    int                                              line = 0;

    /// Attribute value, or nullptr when the attribute is not there.
    const std::string* Attr( const char* aName ) const;

    /// Attribute value, or aDefault.
    std::string Get( const char* aName, const std::string& aDefault = std::string() ) const;

    bool Has( const char* aName ) const { return Attr( aName ) != nullptr; }

    /// First child element with this name, or nullptr.
    const XmlNode* Child( const char* aName ) const;

    /// Follow a path of child names ("drawing/board/signals"), nullptr if any is missing.
    const XmlNode* Path( const char* aPath ) const;
};

/// Parse a whole document and return its root element. Throws ParseError (sexpr.h) with the
/// byte offset of the problem.
XmlNode ParseXml( const char* aData, size_t aLen );

/// The name of the root element without parsing the document ("" if there is none in the
/// first few kilobytes), e.g. "eagle".
std::string XmlRootName( const char* aData, size_t aLen );

} // namespace kp

#endif
