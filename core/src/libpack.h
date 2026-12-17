/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Library packs: a whole part library (KiCad's footprint libraries, 15,000 files) in one
 * read-only file that ships inside the apps. The items keep their file text byte for byte;
 * they are stored in library order in zlib blocks of about 256 KB, so opening a pack only
 * reads its index and reading one item inflates one block. The index has each item's name,
 * description and keywords for the search.
 *
 * File layout (little endian):
 *   8 bytes  magic "NLPACK\0" + format version (1)
 *   u32      kind (LibPack::KIND)
 *   u32      index size, u32 compressed index size, u32 crc32 of the index
 *   ...      compressed index, then the compressed blocks back to back
 * Index: strings are a varint length + bytes, numbers are varints.
 *   source, version, licence
 *   library count; per library: name, item count
 *   block count; per block: compressed size, size, crc32 (u32)
 *   per item (in library order): name, description, keywords, block, offset, size
 */
#ifndef NETLOOM_LIBPACK_H
#define NETLOOM_LIBPACK_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kp
{

/// A pack in memory. The bytes are not copied (the apps map the file); they must outlive it.
/// Every const function may be called from several threads at once.
class LibPack
{
public:
    enum KIND : uint32_t
    {
        FOOTPRINTS = 0, ///< .kicad_mod files, libraries = .pretty folders
        SYMBOLS = 1,
        MODELS = 2
    };

    struct Library
    {
        std::string name;
        int32_t     first = 0; ///< first item
        int32_t     count = 0;
    };

    struct Item
    {
        std::string name, descr, keywords;
        int32_t     library = 0;
        uint32_t    block = 0, offset = 0, size = 0;
        std::string searchName, searchText; ///< lower case: name; library, description, keywords
    };

    /// Throws std::runtime_error when the data is not a pack this version can read.
    LibPack( const uint8_t* aData, size_t aLength );

    uint32_t                    Kind() const { return m_kind; }
    const std::string&          Source() const { return m_source; }
    const std::string&          Version() const { return m_version; }
    const std::string&          Licence() const { return m_licence; }
    const std::vector<Library>& Libraries() const { return m_libraries; }
    const std::vector<Item>&    Items() const { return m_items; }

    /// "Library:Name" -> item index, -1 when there is none.
    int32_t Find( std::string_view aId ) const;

    /// Items that contain every word of aQuery in the name, library, description or keywords
    /// (ASCII case ignored), best match first: words found in the name before words found
    /// elsewhere, whole words before parts of words, then shorter names. aLibrary >= 0 searches one library. An empty query
    /// gives every item in library order.
    std::vector<int32_t> Search( std::string_view aQuery, int32_t aLibrary, size_t aMax ) const;

    /// The text of an item as it was packed. False when the block is damaged.
    bool Read( int32_t aItem, std::string& aOut ) const;

private:
    struct Block
    {
        size_t   begin = 0;
        uint32_t packed = 0, size = 0, crc = 0;
    };

    const uint8_t*       m_data;
    uint32_t             m_kind = 0;
    std::string          m_source, m_version, m_licence;
    std::vector<Library> m_libraries;
    std::vector<Block>   m_blocks;
    std::vector<Item>    m_items;
};

/// Makes packs (kpcli libpack; not used by the apps).
class LibPackWriter
{
public:
    LibPackWriter( uint32_t aKind, std::string aSource, std::string aVersion, std::string aLicence );

    /// Items of one library must be added together, in the order they are to be listed.
    void Add( const std::string& aLibrary, const std::string& aName, const std::string& aDescr,
              const std::string& aKeywords, std::string_view aText );

    /// A footprint file: the description and keywords are taken from its text.
    /// One symbol of a .kicad_sym file; a derived symbol keeps its "extends".
    void AddSymbol( const std::string& aLibrary, const std::string& aName, std::string_view aText, int aVersion );
    void AddFootprint( const std::string& aLibrary, const std::string& aName, std::string_view aText );

    std::string Finish();

private:
    void flushBlock();

    struct Lib
    {
        std::string name;
        uint32_t    count = 0;
    };

    uint32_t         m_kind;
    std::string      m_source, m_version, m_licence;
    std::vector<Lib> m_libraries;
    std::string      m_blockIndex, m_itemIndex, m_data, m_block;
    uint32_t         m_blocks = 0;
};

} // namespace kp

#endif
