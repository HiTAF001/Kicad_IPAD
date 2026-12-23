/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */


/*
 * Small calculators (KiCad's pcb_calculator and a few more): regulator, divider, LED resistor,
 * RC filter, resistor combinations, E series, colour code, track width, via, electrical spacing,
 * fusing current, cable, wavelength, attenuators, board classes, galvanic corrosion.
 *
 * A tool is a list of fields and a function that turns their texts into rows; the apps draw the
 * form from that, so a tool is written (and checked, tools/oracle/calc_check.py) once.
 */
#ifndef NETLOOM_CALC_TOOLS_H
#define NETLOOM_CALC_TOOLS_H

#include <cstdint>
#include <string>
#include <vector>

namespace kp
{

struct ToolField
{
    enum Kind
    {
        NUMBER = 0, ///< in the unit of the field
        VALUE = 1,  ///< may have an SI letter: 4k7, 100n
        TEXT = 2,   ///< several values
        CHOICE = 3  ///< the value is the index of the choice
    };

    const char*              key;
    const char*              label; ///< English, for Tr()
    const char*              unit;
    const char*              value; ///< what the form starts with
    Kind                     kind = NUMBER;
    std::vector<const char*> choices = {}; ///< English, for Tr()
};

struct ToolRow
{
    enum Kind
    {
        RESULT = 0,
        HEADING = 1, ///< the label alone
        NOTE = 2     ///< the value alone
    };

    Kind        kind = RESULT;
    std::string label;
    std::string value;
    double      number = 0;  ///< the result in SI units (mm for lengths of a board), for the checks
    int32_t     color = -1;  ///< 0xRRGGBB of a colour band
};

struct ToolResult
{
    std::string          error; ///< translated; empty when the rows are good
    std::vector<ToolRow> rows;
    std::vector<bool>    used; ///< fields that count with the chosen options
};

struct CalcTool
{
    const char*            id;
    const char*            name; ///< English, for Tr()
    const char*            note; ///< English, for Tr(): what it assumes
    std::vector<ToolField> fields;
};

const std::vector<CalcTool>& CalcTools();

/// aValues: a text for every field (missing ones: the start value).
ToolResult RunCalcTool( size_t aTool, const std::vector<std::string>& aValues );

/// "4k7", "4.7k", "4,7 kΩ", "100n", "1e3"; false for anything else.
bool ParseSiValue( const std::string& aText, double& aValue );

/// "4.7 kΩ", four digits at most.
std::string FormatSiValue( double aValue, const char* aUnit );

} // namespace kp

#endif
