/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Schematic electrical rule check (ERC), matching KiCad 10 behaviour: rule severities and the
 * 12x12 pin-to-pin matrix come from the project file (.kicad_pro "erc" section) or KiCad 10's
 * defaults, and exclusions mark matching violations with severity EXCLUSION.
 */
#ifndef NETLOOM_SCH_ERC_H
#define NETLOOM_SCH_ERC_H

#include "schematic.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

/// Severity of an ERC violation (or IGNORE when disabled in settings).
enum class ErcSeverity : uint8_t
{
    ERROR = 0,
    WARNING = 1,
    EXCLUSION = 2,
    IGNORE = 3
};

/// Implemented schematic ERC checks, in priority order.
enum class ErcCode : uint8_t
{
    PIN_NOT_CONNECTED = 0,
    NO_CONNECT_CONNECTED,
    NO_CONNECT_DANGLING,
    LABEL_DANGLING,
    ISOLATED_PIN_LABEL,
    UNCONNECTED_WIRE_ENDPOINT,
    WIRE_DANGLING,
    PIN_TO_PIN,
    PIN_NOT_DRIVEN,
    POWER_PIN_NOT_DRIVEN,
    HIER_LABEL_MISMATCH,
    SIMILAR_LABELS,
    MULTIPLE_NET_NAMES,
    DIFFERENT_UNIT_NET,
    DUPLICATE_REFERENCE,
    UNANNOTATED,
    ENDPOINT_OFF_GRID,
    GLOBAL_LABEL_DANGLING,
    SINGLE_GLOBAL_LABEL,
    MISSING_UNIT,
    COUNT
};

/// KiCad's rule key (e.g. "pin_not_connected").
const char* ErcKey( ErcCode aCode );

/// Short English title (translatable via Tr()).
const char* ErcTitle( ErcCode aCode );

/// KiCad 10 default severity for a rule.
ErcSeverity DefaultErcSeverity( ErcCode aCode );

/// One parsed entry of KiCad's "erc_exclusions" list (type key + item UUIDs).
struct ErcExclusion
{
    std::string              type;
    std::vector<std::string> uuids;
};

/// ERC settings: per-rule severities, 12x12 pin-to-pin matrix, connection grid and exclusions.
struct ErcSettings
{
    ErcSeverity               severity[(int) ErcCode::COUNT];
    uint8_t                   pinMap[12][12];         ///< 0 = ok, 1 = warning, 2 = error (KiCad pin type order)
    double                    connectionGridMm = 1.27; ///< connection grid in mm (default 50 mil; <= 0 disables check)
    std::vector<ErcExclusion> exclusions;

    /// Initialise with KiCad 10's default severities and pin matrix.
    ErcSettings();
};

/// Read ERC settings from a .kicad_pro JSON buffer (null or empty -> KiCad 10 defaults).
ErcSettings ResolveErcSettings( const char* aProject, size_t aProjectLen );

/// One item referenced by an ERC violation.
struct ErcItem
{
    std::string description;
    Pt          pos;
    std::string uuid;
};

/// One schematic ERC violation on a sheet instance.
struct ErcViolation
{
    ErcCode              code = ErcCode::PIN_NOT_CONNECTED;
    ErcSeverity          severity = ErcSeverity::ERROR;
    int                  sheet = 0; ///< index into Schematic::sheets
    std::string          description;
    std::vector<ErcItem> items;
};

/// Run all enabled schematic ERC checks on a loaded schematic.
std::vector<ErcViolation> RunSchematicErc( const Schematic& aSch, const ErcSettings& aSettings );

} // namespace kp

#endif
