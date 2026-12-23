/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Length tuning: makes the tracks of a net exactly as long as asked for, by meanders on the
 * selected line.
 *
 * The line is the run of straight segments the selected track belongs to (one net, width and
 * layer; its inner joints join two segments and nothing else). Bumps go on its segments, the
 * selected one first and then its neighbours, on both sides in turn or on one side only. Every
 * bump gets as high as the design rules leave room for (clearances, holes, board edge, areas
 * without tracks), and all are then lowered to one height so that the length is exact. A piece
 * of the line that other copper of the net joins stays as it is.
 *
 * The result is written as one of KiCad's tuning patterns (KiCad 8 and later), so KiCad can edit
 * it again; older files get plain tracks and arcs. The tracks of an existing pattern are tuned
 * anew from its base line.
 *
 * The length is the one the app shows for a net: all its tracks and arcs, vias not counted.
 */
#ifndef NETLOOM_TUNE_H
#define NETLOOM_TUNE_H

#include "board.h"
#include "drc.h"
#include "edit.h"

#include <memory>
#include <string>
#include <vector>

namespace kp
{

struct TuneOptions
{
    double target = 0.0;         ///< length of the net's tracks afterwards, mm
    double minAmplitude = 0.2;   ///< from the line to the middle of a bump's top, mm
    double maxAmplitude = 1.0;
    double spacing = 0.6;        ///< between the middles of neighbouring legs, mm
    int    cornerPercent = 80;   ///< corner radius: 100 = half the spacing
    int    side = 0;             ///< 0 = both in turn, 1 = right of the line only, -1 = left only
};

struct TuneResult
{
    bool        ok = false;      ///< there is something to write
    bool        reached = false; ///< the length is the one asked for
    std::string message;         ///< why not (translated)
    int         net = 0;
    int         layer = -1;
    double      width = 0.0;
    double      target = 0.0;
    double      lengthNow = 0.0;
    double      lengthNew = 0.0;
    int         bumps = 0;
    bool        leftFirst = false; ///< the first bump is on the left
    Path        baseLine;        ///< of the part that is replaced
    Path        path;            ///< its new centre line, for the preview (arcs as short segments)
    TuneOptions options;

    std::vector<NewTrack> tracks;
    std::vector<NewArc>   arcs;
    std::vector<int>      oldTracks, oldArcs; ///< what they replace
    int                   oldPattern = -1;    ///< index into Board::tuningPatterns
};

class Tuner
{
public:
    /// The line of a track, or the pattern a track or arc belongs to. aBoard must outlive this.
    Tuner( const Board& aBoard, const DesignRules& aRules, ItemType aType, int aIndex );
    ~Tuner();

    /// Why this item cannot be tuned (translated), "" if it can.
    const std::string& Error() const { return m_error; }

    bool   HasPattern() const { return m_pattern >= 0; }
    int    Net() const { return m_net; }
    double LengthNow() const { return m_lengthNow; }
    double LengthStraight() const { return m_lengthStraight; } ///< without the pattern

    /// Sizes that suit the track: legs three widths apart, or what the clearance needs.
    TuneOptions Defaults() const;

    TuneResult Plan( const TuneOptions& aOptions ) const;

    /// The plain line in place of the pattern.
    TuneResult Straighten() const;

private:
    struct Bump
    {
        int    segment = 0;
        double at = 0.0;      ///< first leg, along the segment
        int    side = 1;
        double room = 0.0;    ///< greatest amplitude
    };

    struct Frame;

    void   collectLine( int aTrack );
    bool   usePattern( int aPattern );
    Path   bumpPath( const Frame& aFrame, double x, int aSide, double aSpacing, double aAmplitude,
                     double aRadius ) const;
    double room( const TuneOptions& aOptions, double aRadius, int aSegment, double aAt, int aSide,
                 const std::vector<Bump>& aPlaced ) const;
    void   fill( const TuneOptions& aOptions, double aRadius, int aSegment, int aFirstSide,
                 std::vector<Bump>& aBumps ) const;
    double extra( const std::vector<Bump>& aBumps, size_t aCount, double aAmplitude, double aRadius,
                  double aSpacing ) const;
    void   build( const std::vector<Bump>& aBumps, double aAmplitude, double aRadius, TuneResult& aOut ) const;

    const Board&                m_board;
    const DesignRules&          m_rules;
    std::unique_ptr<TrackCheck> m_check;
    std::string                 m_error;
    int                         m_net = 0, m_layer = -1, m_pattern = -1;
    int                         m_selected = 0; ///< segment to begin with
    double                      m_width = 0.2, m_lengthNow = 0.0, m_lengthStraight = 0.0;
    Path                        m_line;         ///< corners of the line
    std::vector<int>            m_tracks, m_arcs; ///< all items of the line
    std::vector<std::pair<int, int>> m_span;    ///< per entry of m_tracks: its segment (no pattern)
};

/// Length of a net's tracks and arcs, mm.
double NetTrackLength( const Board& aBoard, int aNet );

/// Length of an arc track, mm.
double ArcTrackLength( const Pt& aStart, const Pt& aMid, const Pt& aEnd );

/// Write a result (one undo step): the old items go, the new ones come with KiCad's pattern.
bool ApplyTune( EditTarget& t, const TuneResult& aResult, const std::string& aLabel, std::string& aError );

} // namespace kp

#endif
