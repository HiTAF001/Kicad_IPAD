/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

/*
 * KiCad custom design rules (.kicad_dru) for Netloom's DRC (YH0): the rule file is read with
 * its own reader, written from KiCad's documented behaviour and checked against kicad-cli
 * (tools/oracle/dru_drc_check.py), no KiCad code.
 *
 * Applied: track_width, via_diameter, hole_size and (YH1) diff_pair_gap with min / max,
 * diff_pair_uncoupled with max, (YH2) length, skew and via_count, a (layer ...) of a name,
 * "outer" or "inner", (severity ...), and conditions on one item built from
 *   A.NetClass, A.NetName, A.Type, A.Layer   == / != (strings: * and ?, case ignored)
 *   A.inDiffPair('pattern'), A.hasNetclass('name'), A.isPlated()
 *   && || ! and parentheses.
 * As in KiCad 10 (checked with kicad-cli): of the rules that match an item, the last one in the
 * file names the violation and gives its severity; a minimum or maximum it does not set comes
 * from the earlier matching rules, and a minimum none of them sets from the board setup (then
 * the violation is the board's). Rules Netloom cannot evaluate (other properties, B.
 * conditions, other constraints) are listed as not applied instead of being guessed.
 */

#ifndef NETLOOM_CUSTOM_RULES_H
#define NETLOOM_CUSTOM_RULES_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace kp
{

enum class RuleConstraint : uint8_t
{
    TRACK_WIDTH,
    VIA_DIAMETER,
    HOLE_SIZE,
    DIFF_PAIR_GAP,       ///< YH1
    DIFF_PAIR_UNCOUPLED, ///< YH1: maximum uncoupled length
    LENGTH,              ///< YH2: routed length of a net
    SKEW,                ///< YH2: how much shorter than the longest net of the rule
    VIA_COUNT,
    OTHER
};

/// What a rule condition can ask about one board item.
struct RuleSubject
{
    const char*        type = "";       ///< "Track", "Via", "Pad"
    std::string        netName;         ///< as in the file, "" = no net
    std::string        netClass;        ///< "Default" if none
    std::string        layer;           ///< canonical layer name ("F.Cu"), "" = not layer specific
    bool               outerLayer = false;
    bool               plated = false;
    std::string        layerProperty;            ///< A.Layer where it is not layer (pads)
    const std::vector<std::string>* classes = nullptr; ///< all net classes, for hasNetclass
    std::vector<std::string> layers;    ///< layers the item exists on (vias, pads)
    const std::unordered_set<std::string>* boardNets = nullptr; ///< for inDiffPair: is the other net there
};

struct RuleLimits
{
    double min = -1.0;   ///< mm, < 0 = none
    double max = -1.0;
    double opt = -1.0;
};

class CustomRules
{
public:
    CustomRules();
    ~CustomRules();
    CustomRules( CustomRules&& ) noexcept;
    CustomRules& operator=( CustomRules&& ) noexcept;

    /// Reads a .kicad_dru. False (with aError) only when the file cannot be read at all; rules
    /// Netloom cannot apply are kept out and listed in Unsupported().
    bool Parse( const std::string& aText, std::string& aError );

    bool Empty() const;

    /// The limits of aType for the item, merged from the matching rules (see above; opt too: the
    /// last one that gives it). Returns
    /// the index of the last matching rule, -1 if none matches (aLimits then has neither).
    /// With aOther (two items, as KiCad's pair checks), a condition holds if it holds for
    /// either item.
    int Find( RuleConstraint aType, const RuleSubject& aSubject, RuleLimits& aLimits,
              const RuleSubject* aOther = nullptr ) const;

    /// The limits a rule gives by itself; false if it has no such constraint. aInPairs: the
    /// skew counts between the two nets of a pair only (within_diff_pairs).
    bool OwnLimits( int aRule, RuleConstraint aType, RuleLimits& aLimits, bool* aInPairs = nullptr ) const;
    bool Has( RuleConstraint aType ) const;

    const std::string& RuleName( int aRule ) const;
    /// Severity given by the rule: 0 = error, 1 = warning, 2 = ignore, -1 = not given.
    int RuleSeverity( int aRule ) const;

    /// "rule name: reason" for each rule (or part of one) that is not applied.
    const std::vector<std::string>& Unsupported() const;
    int RuleCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

/// KiCad's wildcard match (* and ?), case-insensitive.
bool WildcardMatch( const std::string& aPattern, const std::string& aText );

/// Base name of a differential pair net ("USB_D+" -> "USB_D", "DP_P" -> "DP_") and the other
/// net's name; false if the name has no pair suffix. aPolarity: +1 for the positive net
/// (+ or P), -1 for the negative one.
bool DiffPairBase( const std::string& aNet, std::string& aBase, std::string& aOther, int* aPolarity = nullptr );

} // namespace kp

#endif
