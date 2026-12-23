/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * "Update PCB from Schematic". The schematic's symbols and nets are compared with a board the
 * way KiCad 10's BOARD_NETLIST_UPDATER does it with its default options, which gives a plan:
 * what would change (references, values, symbol associations, fields, the "do not place" /
 * "exclude from BOM" / "exclude from position files" attributes, pad nets, pin functions and
 * types, nets, and the tracks, vias and zones that KiCad's connectivity moves with their pads)
 * and what is only reported (footprints that have no symbol, other footprint library ids).
 * Missing footprints are added when their library files are given (ResolveMissingFootprints).
 * One deliberate difference: a footprint without a matching symbol path is matched by its
 * reference designator, like KiCad's "Re-link footprints to schematic symbols" option.
 * The plan is applied to the board's Document in one undo step; only the touched items are
 * rewritten, in the file's own format. tools/oracle/sch_pcb_update.py checks it against KiCad.
 */
#ifndef NETLOOM_SCH_TO_PCB_H
#define NETLOOM_SCH_TO_PCB_H

#include "board.h"
#include "edit.h"
#include "place.h"
#include "schematic.h"

#include <functional>
#include <string>
#include <vector>

namespace kp
{

/// Kind of a line of the plan (the values are part of the C API, see kpcore.h).
enum class UpdateKind : int
{
    MATCH_REFERENCE = 1,     ///< footprint found through its reference designator, not its symbol path
    REFERENCE = 2,           ///< reference designator changes
    VALUE = 3,               ///< value changes
    ASSOCIATION = 4,         ///< the footprint's symbol path changes
    FOOTPRINT_DIFFERS = 5,   ///< footprint library id differs from the symbol's (report only)
    CONNECT = 6,             ///< a pad gets a net
    RECONNECT = 7,           ///< a pad moves to another net
    DISCONNECT = 8,          ///< a pad loses its net
    NO_PIN = 9,              ///< a pad has no pin in the symbol (warning)
    NET_ADD = 10,            ///< a net is added
    NET_RENAME = 11,         ///< a net is renamed in place (tracks, vias and zones follow)
    NET_REMOVE = 12,         ///< an unused net is removed
    NET_ITEMS_STAY = 13,     ///< tracks, vias and zones stay on a net whose pads moved (report only)
    NET_KEPT = 14,           ///< a net without pads is kept because tracks, vias or zones use it
    MISSING_FOOTPRINT = 15,  ///< a symbol has no footprint on the board (report only)
    EXTRA_FOOTPRINT = 16,    ///< a footprint has no symbol (report only, it is kept)
    INCOMPLETE = 17,         ///< the schematic is incomplete (sub-sheets missing)
    ITEMS_RECONNECT = 18,    ///< tracks and vias move to another net with their pads
    ZONE_RECONNECT = 19,     ///< a zone on a net the schematic no longer has moves to another net
    FIELDS = 20,             ///< footprint fields (datasheet, description, user fields) change
    ATTRIBUTE = 21,          ///< "do not place", "exclude from BOM" or "exclude from position files" changes
    PIN_FUNCTIONS = 22,      ///< pad pin functions / pin types change
    ADD_FOOTPRINT = 23       ///< a missing footprint is added from its library
};

enum class UpdateSeverity : int
{
    ACTION = 0,  ///< applied by the update
    INFO = 1,    ///< report only
    WARNING = 2  ///< report only, needs a look
};

struct UpdateLine
{
    UpdateKind     kind = UpdateKind::MATCH_REFERENCE;
    UpdateSeverity severity = UpdateSeverity::INFO;
    int            footprint = -1; ///< board footprint index the line is about, -1 = none
    std::string    text;           ///< translated, one line
};

struct UpdateCounts
{
    int symbols = 0;             ///< symbols that go to the board
    int footprints = 0;          ///< footprints on the board
    int matchedByPath = 0;
    int matchedByReference = 0;
    int referenceChanges = 0;
    int valueChanges = 0;
    int associationChanges = 0;
    int footprintDiffers = 0;
    int padsConnected = 0;       ///< pads that get a net
    int padsReconnected = 0;
    int padsDisconnected = 0;
    int netsAdded = 0;
    int netsRenamed = 0;
    int netsRemoved = 0;
    int missingFootprints = 0;
    int extraFootprints = 0;
    int netsWithItemsLeft = 0;   ///< nets whose tracks, vias or zones stay put although pads moved
    int itemsReconnected = 0;    ///< tracks, arcs and vias that move to another net
    int zonesReconnected = 0;
    int fieldUpdates = 0;        ///< footprints whose fields change
    int attributeChanges = 0;
    int pinUpdates = 0;          ///< pads whose pin function or pin type changes
    int footprintsAdded = 0;     ///< missing footprints added from the libraries
    int warnings = 0;
    int changes = 0;             ///< edits an update would make (0 = the board is up to date)
};

/// What an update does, and its description.
struct PcbUpdate
{
    struct PadChange
    {
        int         pad = -1;    ///< index in Board::pads
        std::string net;         ///< new net name, empty = no net
    };

    struct PinChange
    {
        int         pad = -1;           ///< index in Board::pads
        std::string function, type;     ///< empty = none
    };

    struct FootprintChange
    {
        int         footprint = -1; ///< index in Board::footprints
        bool        setReference = false, setValue = false, setPath = false; ///< setPath with no path: remove it
        std::string reference, value, path;
        std::vector<PadChange> pads;
        bool        setFields = false;  ///< set (or add) every field of the symbol
        std::vector<std::pair<std::string, std::string>> fields;
        bool        setAttributes = false;
        bool        dnp = false, excludeFromBom = false, excludeFromPosFiles = false;
        std::vector<PinChange> pins;
    };

    struct NetRename
    {
        std::string from, to;
    };

    /// A track, arc, via or zone that moves to another net.
    struct ItemChange
    {
        enum Kind : int { TRACK, ARC, VIA, ZONE };

        Kind        kind = TRACK;
        int         index = -1; ///< index in Board::tracks / arcs / vias / zones
        std::string net;        ///< new net name
    };

    std::vector<UpdateLine>      lines;
    UpdateCounts                 counts;
    bool                         incomplete = false; ///< sub-sheet files are missing: do not apply
    std::vector<FootprintChange> footprints;
    std::vector<NetRename>       renames;
    std::vector<ItemChange>      items;
    std::vector<std::string>     addedNets;   ///< in the order the pads need them
    std::vector<std::string>     removedNets; ///< declared nets that nothing uses any more

    /// A symbol without footprint on the board. With its library text (ResolveMissingFootprints)
    /// the update adds it, else it is only reported.
    struct MissingFootprint
    {
        int          line = -1; ///< its line in lines
        NewFootprint footprint; ///< libText empty = not found
        BBox         box;       ///< the room it takes around its origin, once it is found
    };

    std::vector<MissingFootprint> missing;
};

/// A schematic symbol instance: sheet index in Schematic::sheets and symbol index in its SchScreen.
struct SchSymbolRef
{
    int sheet = -1;
    int symbol = -1;
};

/// Result of matching a schematic's components against a board's footprints: by symbol path
/// first, then by reference designator (the same matching PlanPcbUpdate uses).
struct SchPcbMatch
{
    std::vector<int>                       footprintOfComponent; ///< component index -> footprint index, -1 if none
    std::vector<char>                      matchedByReference;   ///< component index -> 1 if matched by reference
    std::vector<char>                      footprintUsed;        ///< footprint index -> 1 if matched or board-only
    std::vector<std::vector<SchSymbolRef>> symbolsOfFootprint;   ///< footprint index -> all (sheet, symbol) units
    std::vector<std::vector<int>>          footprintOfSymbol;    ///< [sheet][symbol] -> footprint index, -1 if none
};

/// Match schematic symbols and board footprints by symbol path, then by reference designator, for
/// cross-probing: board-only footprints take part too (KiCad selects by reference).
SchPcbMatch MatchSchematicToBoard( const Schematic& aSch, const Board& aBoard );

/// Compare the schematic (with its nets built, see BuildSchematicNets) with the board.
void PlanPcbUpdate( const Schematic& aSch, const Board& aBoard, PcbUpdate& aPlan );

/// Give missing footprints their library text: aLoad("Lib:Name") returns the .kicad_mod text or
/// "" when the library has none. Found ones become ADD_FOOTPRINT actions, placed side by side below
/// the board outline and what already lies there, with the nets their pins need.
void ResolveMissingFootprints( PcbUpdate& aPlan, const Board& aBoard,
                               const std::function<std::string( const std::string& )>& aLoad );

/// Apply a plan to the document in one undo step. aPlan must come from the board in aTarget.
bool ApplyPcbUpdate( EditTarget& aTarget, const PcbUpdate& aPlan, std::string& aError );

/// Plan and apply. False with aError set when there is nothing to change or the update cannot
/// be done (incomplete schematic, a board file this code cannot extend).
bool UpdatePcbFromSchematic( EditTarget& aTarget, const Schematic& aSch, std::string& aError );

/// The plan as text, one line per entry: "<kind> <severity> <text>" (for tests and kpcli).
std::string PcbUpdateText( const PcbUpdate& aPlan );

} // namespace kp

#endif
