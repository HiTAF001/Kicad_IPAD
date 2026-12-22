/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * In-place editor for KiCad project design rules and net classes (.kicad_pro).
 */
#ifndef NETLOOM_PROJECT_RULES_H
#define NETLOOM_PROJECT_RULES_H

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace kp
{

struct ViaSize
{
    double diameter = 0.0;
    double drill = 0.0;
};

struct DiffPairSize
{
    double width = 0.0;
    double gap = 0.0;
    double viaGap = 0.0;
};

/// Holds a .kicad_pro JSON document and edits board design rules, pre-defined size lists, net
/// classes and netclass patterns in place so untouched bytes remain unchanged.
class ProjectRules
{
public:
    ProjectRules();
    ~ProjectRules();

    ProjectRules( ProjectRules&& ) noexcept;
    ProjectRules& operator=( ProjectRules&& ) noexcept;

    /// Parse a .kicad_pro JSON document (empty input creates the smallest valid KiCad 10 file).
    /// Returns false on malformed JSON.
    bool Open( const char* aJson, size_t aLen );

    /// Current .kicad_pro JSON text.
    const std::string& Text() const { return m_text; }

    /// Value of a board.design_settings.rules key, or NaN if not present or unknown.
    /// What KiCad takes for a rule that is not in the file; NaN for an unknown key.
    static double RuleDefault( const std::string& aKey );
    double GetRule( const char* aKey ) const;

    /// Set a board.design_settings.rules key in place.
    bool SetRule( const char* aKey, double aValue, std::string& aError );

    /// Number of net classes (at least 1: "Default").
    int ClassCount() const;

    /// Name of net class aIndex (valid until the next edit), or "" if out of range.
    const char* ClassName( int aIndex ) const;

    /// Numeric value on net class aIndex, or NaN if not set or unknown.
    double GetClassValue( int aIndex, const char* aKey ) const;

    /// Set a numeric value on net class aIndex; NaN clears the override (refused for "Default").
    bool SetClassValue( int aIndex, const char* aKey, double aValue, std::string& aError );

    /// Add a new net class with the next priority.
    bool AddClass( const char* aName, std::string& aError );

    /// Rename a net class and update netclass_patterns and netclass_assignments.
    bool RenameClass( int aIndex, const char* aNewName, std::string& aError );

    /// Remove a net class and its entries in netclass_patterns (and netclass_assignments).
    bool RemoveClass( int aIndex, std::string& aError );

    /// Net class assignment patterns (net_settings.netclass_patterns).
    int  PatternCount() const;
    bool GetPattern( int aIndex, const char*& aPattern, const char*& aNetClass ) const;
    bool AddPattern( const char* aPattern, const char* aNetClass, std::string& aError );
    bool RemovePattern( int aIndex, std::string& aError );

    /// Pre-defined size lists (without the leading all-zeros "from net class" entry).
    std::vector<double>       TrackWidths() const;
    bool                      SetTrackWidths( const double* aWidths, int aCount, std::string& aError );
    std::vector<ViaSize>      ViaSizes() const;
    bool                      SetViaSizes( const double* aDiameters, const double* aDrills, int aCount,
                                           std::string& aError );
    std::vector<DiffPairSize> DiffPairSizes() const;
    bool                      SetDiffPairSizes( const double* aWidths, const double* aGaps, const double* aViaGaps,
                                                int aCount, std::string& aError );

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string           m_text;
};

} // namespace kp

#endif
