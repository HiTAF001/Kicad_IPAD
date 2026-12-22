/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * KiCad stroke font: glyph decoding and text layout following KiCad's KIFONT::STROKE_FONT /
 * KIFONT::FONT behaviour, so text lands where KiCad draws it.
 */
#ifndef NETLOOM_STROKE_FONT_H
#define NETLOOM_STROKE_FONT_H

#include "board.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace kp
{

struct StrokeGlyph
{
    double            width = 0.0; ///< advance in font units (multiply by glyph width)
    std::vector<Path> strokes;     ///< polylines in font units, y down, baseline at 0
};

struct TextLayout
{
    Pt     pos;              ///< anchor
    double sizeX = 1.0;
    double sizeY = 1.0;
    double thickness = 0.15;
    double angle = 0.0;      ///< degrees, KiCad sense
    double lineSpacing = 1.0;
    bool   mirror = false;
    bool   italic = false;
    HAlign hAlign = HAlign::CENTER;
    VAlign vAlign = VAlign::CENTER;
};

/// One line of a laid out text, before the layout's mirroring and rotation about its position.
struct TextLine
{
    std::u32string text;        ///< without markup
    Pt             start;       ///< left end of the baseline
    double         width = 0.0; ///< advance
};

class StrokeFont
{
public:
    static const StrokeFont& Get();

    /// Lay out (possibly multi-line, KiCad-markup) UTF-8 text into stroke polylines in board
    /// coordinates. Each polyline should be drawn with the layout thickness.
    void Layout( const std::string& aUtf8, const TextLayout& aLayout,
                 std::vector<Path>& aStrokes ) const;

    /// The lines Layout draws, as text and position (searchable text in page output).
    void Lines( const std::string& aUtf8, const TextLayout& aLayout, std::vector<TextLine>& aLines ) const;

    /// Size of the text block (widest line, total height) as Layout would place it, before
    /// rotation. Height is sizeY * 1.17 for the first line plus the interline for the others.
    Pt Extents( const std::string& aUtf8, const TextLayout& aLayout ) const;

private:
    StrokeFont();

    const StrokeGlyph& glyph( uint32_t aCodePoint ) const;
    double             spaceWidth() const;

    struct Run
    {
        std::u32string text;
        int            style = 0; ///< bit0 overbar, bit1 subscript, bit2 superscript
    };

    /// Split into lines, parse the markup and place each line's baseline start.
    void layoutLines( const std::string& aUtf8, const TextLayout& aLayout, std::vector<std::vector<Run>>& aRuns,
                      std::vector<Pt>& aStarts, std::vector<double>& aWidths ) const;

    void   parseMarkup( const std::u32string& aLine, std::vector<Run>& aRuns ) const;
    double drawRuns( const std::vector<Run>& aRuns, const Pt& aStart, const TextLayout& aL,
                     std::vector<Path>* aOut ) const;

    mutable std::mutex                              m_mutex;
    mutable std::unordered_map<uint32_t, std::unique_ptr<StrokeGlyph>> m_cache;
};

/// Decode UTF-8 into UTF-32 (invalid bytes become U+FFFD).
std::u32string DecodeUtf8( const std::string& aText );

} // namespace kp

#endif
