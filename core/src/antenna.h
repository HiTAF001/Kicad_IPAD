/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Antennas made of the board's own copper: sizes from the textbook formulas, a field calculation of
 * the whole board around them (core/em), tuning to the wanted frequency, and the footprint.
 *
 * Formulas: Balanis, Antenna Theory, chapter 14 (patch: width, length, inset feed); the inverted F
 * and the monopole begin as a quarter of a wavelength, the calculation does the rest.
 */
#ifndef NETLOOM_ANTENNA_H
#define NETLOOM_ANTENNA_H

#include "part_edit.h"

#include <functional>
#include <string>
#include <vector>

namespace kp
{

enum class AntennaKind : int
{
    PATCH = 0,  ///< microstrip patch with an inset feed, ground on the whole back
    INVERTED_F, ///< at the edge of the ground, on the front
    MONOPOLE    ///< a quarter-wave strip at the edge of the ground
};

/// What the antenna sits on (mm).
struct AntennaBoard
{
    double er = 4.4;
    double tanD = 0.02;
    double height = 1.6;
    double copper = 0.035;
};

struct AntennaRect
{
    double x0, y0, x1, y1;
    bool   top;
};

/// The antenna and its board: x to the right, y up (mm), the board's lower left corner is 0, 0.
struct AntennaShape
{
    double                   width = 0.0, length = 0.0; ///< the board
    std::vector<AntennaRect> copper;
    std::vector<AntennaRect> vias;                      ///< as squares of their diameter
    AntennaRect              feed{};
    int                      feedAxis = 0;              ///< 0: through the board, 1: along x, 2: along y
};

struct AntennaResult
{
    bool                valid = false;
    std::vector<double> freqs;      ///< Hz
    std::vector<double> s11;        ///< dB
    std::vector<double> resistance, reactance;
    double              best = 0.0; ///< Hz, where the reflection is least
    double              bestDb = 0.0;
    double              lower = 0.0, upper = 0.0; ///< the band under -10 dB around it, 0 = none
    double              atDb = 0.0;               ///< the reflection at the wanted frequency
    double              atR = 0.0, atX = 0.0;
    double              directivity = 0.0;        ///< dBi at the wanted frequency
    double              efficiency = 0.0;         ///< 0..1
    double              gain = 0.0;               ///< dBi, without the reflection
    std::vector<double> pattern;                  ///< directivity, theta 0..180 by phi 0..360, every 5 degrees
    double              cells = 0.0, steps = 0.0, seconds = 0.0;
    bool                settled = false; ///< false: the limit of steps came before the fields had died away
};

class Antenna
{
public:
    /// 0..1 of the whole work; false stops it.
    using Tell = std::function<bool( double aPart )>;

    Antenna( AntennaKind aKind, double aFrequency, const AntennaBoard& aBoard );

    AntennaKind Kind() const { return m_kind; }
    double      Frequency() const { return m_freq; }

    /// The settings and the sizes for the screens (the fields of the part editor).
    std::vector<PartField> Fields() const;
    /// Change one: the frequency and the board bring new sizes from the formulas.
    bool Set( const std::string& aKey, const std::string& aValue, std::string& aError );
    /// The sizes from the formulas again.
    void Design();

    AntennaShape Shape() const;

    /// Calculate the fields; with aTune the sizes are changed until the antenna works at its frequency.
    /// False: stopped (aError is empty) or not possible.
    bool Run( bool aTune, double aQuality, int aThreads, const Tell& aTell, std::string& aError );
    const AntennaResult& Result() const { return m_result; }
    /// End a calculation after so many steps at the latest, 0 = the usual limit.
    void LimitSteps( uint32_t aSteps ) { m_mostSteps = aSteps; }

    /// The antenna as a .kicad_mod file; pad 1 is the feed, pad 2 the ground.
    std::string Footprint( const std::string& aName ) const;
    std::string DefaultName() const;

    std::string ShapeJson() const;
    std::string ResultJson() const;

private:
    struct Size
    {
        const char* key;
        double      Antenna::*value;
        double      least, most;
    };

    std::vector<Size> sizes() const;
    bool              solve( const Tell& aTell, double aQuality, int aThreads, AntennaResult& aOut,
                             std::string& aError ) const;
    /// What tuning an inverted F has learned: how its two sizes move the resonance and the match.
    struct Tuning
    {
        bool   known = false;
        double size[2] = {};  ///< ln of the quarter wave and of the feed's place
        double found[2] = {}; ///< ln( resonance / wanted ), signed reflection
        double slope[2][2] = { { -1.0, 0.13 }, { 0.0, 0.5 } };
    };

    void              tune( const AntennaResult& aFound, Tuning& aTuning );
    void              tuneInvertedF( const AntennaResult& aFound, Tuning& aTuning );
    void              keepInside();

    AntennaKind   m_kind;
    double        m_freq; ///< Hz
    AntennaBoard  m_board;
    AntennaResult m_result;
    uint32_t      m_mostSteps = 0;

    double m_width = 0.0;      ///< patch: across the feed
    double m_length = 0.0;     ///< patch: along the feed; the others: the long arm
    double m_inset = 0.0;      ///< patch: how deep the feed goes in
    double m_insetGap = 0.0;
    double m_line = 0.0;       ///< patch: width of the feed line
    double m_lineLength = 0.0;
    double m_height = 0.0;     ///< inverted F: above the ground's edge
    double m_trace = 0.0;
    double m_feedAt = 0.0;     ///< inverted F: from the short to the feed
    double m_offset = 0.0;     ///< from the left edge of the board
    double m_groundWidth = 0.0, m_groundLength = 0.0;
};

} // namespace kp

#endif
