/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Editable, lossless view of a .kicad_pcb file.
 *
 * The file is split into its top-level items (footprints, segments, vias, zones, ...). Edits
 * replace, remove or append whole items; everything else is written back byte for byte, so
 * data Netloom does not understand (stackup, net classes, 3D models, groups, ...) survives and
 * diffs stay small. Item indices never change (removed items become tombstones), which keeps
 * undo/redo simple. New items are appended or inserted next to an existing item (InsertBefore,
 * InsertAfter); the file order is kept apart from the indices.
 */
#ifndef NETLOOM_DOCUMENT_H
#define NETLOOM_DOCUMENT_H

#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

struct DocItem
{
    std::string stray; ///< what stands before it and is no item: a name, a comment; stays when the item goes
    std::string ws;    ///< whitespace before the item
    std::string body;  ///< the item itself, "(...)"
    bool        removed = false;
};

class Document
{
public:
    /// Split a file into items. Throws kp::ParseError.
    void Load( const char* aData, size_t aLen );

    std::string Text() const;

    size_t         ItemCount() const { return m_items.size(); }
    const DocItem& Item( size_t aIndex ) const { return m_items[aIndex]; }

    /// Indices of the items that are present, in file order (= parse order of the text).
    std::vector<int> LiveItems() const;

    /// Identifies the current content; changes with every edit, undo and redo.
    uint64_t StateId() const { return m_state; }

    // ---- editing: changes between Begin() and Commit() form one undo step
    void Begin( const std::string& aLabel );
    void Replace( int aIndex, const std::string& aBody );
    void Remove( int aIndex );
    int  Append( const std::string& aBody, const std::string& aWhitespace = "\n\t" );

    /// Insert a new item in front of item aItem in file order (at the end if aItem is not found).
    int InsertBefore( int aItem, const std::string& aBody, const std::string& aWhitespace );

    /// Like Append, but the new item goes right after item aAnchor in the file (e.g. a net
    /// declaration next to the others, which a reader needs before the first item using it).
    int InsertAfter( int aAnchor, const std::string& aBody, const std::string& aWhitespace );

    /// Whitespace in front of the last present item (to indent appended items alike).
    std::string LastItemWhitespace() const;
    void Commit();
    /// Undo the open step (and end an open group).
    void Cancel();

    /// Several edits, each with its own Begin / Commit, as one undo step labelled aLabel (a
    /// selection moved or rotated together). Groups nest; the outermost EndGroup commits.
    void BeginGroup( const std::string& aLabel );
    void EndGroup();

    bool        CanUndo() const { return !m_undo.empty(); }
    bool        CanRedo() const { return !m_redo.empty(); }
    std::string UndoLabel() const { return m_undo.empty() ? std::string() : m_undo.back().label; }
    std::string RedoLabel() const { return m_redo.empty() ? std::string() : m_redo.back().label; }
    bool        Undo();
    bool        Redo();

    /// Forget the redo steps (a document that shares one history with others).
    void ClearRedo() { m_redo.clear(); }

    bool Modified() const { return m_state != m_savedState; }
    void MarkSaved() { m_savedState = m_state; }

    /// Edits of an earlier session: no state of this document is on disk.
    void MarkUnsaved() { m_savedState = 0; }

private:
    struct Change
    {
        int         index;
        std::string oldBody, newBody;
        bool        oldRemoved, newRemoved;
    };

    struct Step
    {
        std::string         label;
        std::vector<Change> changes;
        uint64_t            before = 0;
        uint64_t            after = 0;
    };

    void record( int aIndex, const std::string& aNewBody, bool aNewRemoved );
    int  insertAt( size_t aOrderPos, const std::string& aBody, const std::string& aWhitespace );

    std::string          m_prefix;
    std::string          m_suffix;
    std::vector<DocItem> m_items;
    std::vector<int>     m_order; ///< item indices in file order
    std::vector<Step>    m_undo, m_redo;
    Step                 m_open;
    bool                 m_inStep = false;
    int                  m_group = 0; ///< open BeginGroup calls
    uint64_t             m_state = 1;
    uint64_t             m_savedState = 1;
    uint64_t             m_nextState = 2;
};

} // namespace kp

#endif
