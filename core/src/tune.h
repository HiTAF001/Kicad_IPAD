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
 * it again; older files get plain tracks and arcs. The pattern spans the bumps only; the tracks
 * under its ends are cut, so the rest of the line stays free for another one. The tracks of an
 * existing pattern are tuned anew from its base line and the plain tracks around it.
 *
 * YH2, differential pairs: SKEW tunes the shorter track of a pair to the length of the other
 * one. PAIR makes both longer together: the bumps are laid out on the middle line where the two
 * run side by side, and each track follows it at its distance, so both gain exactly the same.
 *
 * The length is the one KiCad's length rules count (net_length.h).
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

enum class TuneMode { SINGLE, SKEW, PAIR };

struct TuneOptions
{
    double target = 0.0;         ///< length of the net afterwards, mm (PAIR: of the longer one)
    double minAmplitude = 0.2;   ///< from the line to the middle of a bump's top, mm; of a pair: of the inner track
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
    TuneMode    mode = TuneMode::SINGLE;
    int         net = 0;
    int         partner = 0;     ///< SKEW, PAIR: the other net
    int         layer = -1;
    double      width = 0.0;
    double      gap = 0.0;       ///< PAIR: between the two tracks
    double      target = 0.0;
    double      lengthNow = 0.0;
    double      lengthNew = 0.0;
    double      partnerNow = 0.0;
    double      partnerNew = 0.0;
    int         bumps = 0;
    bool        leftFirst = false; ///< the first bump is on the left
    Path        baseLine;        ///< of the part that is replaced
    Path        path;            ///< its new centre line, for the preview (arcs as short segments)
    Path        partnerLine;     ///< the other track beside it: the same for PAIR, as it is for SKEW
    Path        partnerPath;     ///< PAIR
    TuneOptions options;

    std::vector<NewTrack> tracks;             ///< of the pattern
    std::vector<NewArc>   arcs;
    std::vector<NewTrack> rest;               ///< of old tracks that go beyond the pattern
    std::vector<int>      oldTracks, oldArcs; ///< what they replace
    int                   oldPattern = -1;    ///< index into Board::tuningPatterns
};

class Tuner
{
public:
    /// The line of a track, or the pattern a track or arc belongs to (then its mode counts, not
    /// aMode). SKEW takes the shorter track of the pair, whichever is given. aBoard must outlive this.
    Tuner( const Board& aBoard, const DesignRules& aRules, ItemType aType, int aIndex,
           TuneMode aMode = TuneMode::SINGLE );
    ~Tuner();

    /// Why this item cannot be tuned (translated), "" if it can.
    const std::string& Error() const { return m_error; }

    TuneMode Mode() const { return m_mode; }
    bool     HasPattern() const { return m_pattern >= 0; }
    int      Net() const { return m_line[0].net; }
    int      Partner() const { return m_line[1].net; }
    double   LengthNow() const { return m_line[0].lengthNow; }
    double   LengthStraight() const { return m_line[0].lengthStraight; } ///< without the pattern

    /// Sizes that suit the track: legs three widths apart, or what the clearance needs.
    TuneOptions Defaults() const;

    TuneResult Plan( const TuneOptions& aOptions ) const;

    /// The plain line in place of the pattern.
    TuneResult Straighten() const;

private:
    struct Bump
    {
        int    stretch = 0;
        double at = 0.0;      ///< first leg, along the stretch
        int    side = 1;
        double room = 0.0;    ///< greatest amplitude
    };

    /// Tracks in a row; the plain line of a pattern counts as one.
    struct Piece
    {
        int    track = -1; ///< -1 = the pattern
        Path   pts;
        double from = 0.0, to = 0.0; ///< along the whole line
    };

    /// The run of tracks of one net.
    struct Line
    {
        int                 net = 0;
        double              lengthNow = 0.0, lengthStraight = 0.0; ///< of the net
        Path                pts;                                   ///< corners
        std::vector<double> at;                                    ///< length of the line up to each corner
        std::vector<Piece>  pieces;
        std::vector<int>    tracks, arcs;                          ///< the pattern's items
        double              lead = 0.0, tail = 0.0; ///< of those, plain track before and after the base line
        int                 selected = 0;                          ///< segment to begin with
    };

    struct Frame;
    struct Stretch;

    bool   choose( int aTrack );
    int    trackBeside( const Pt& aStart, const Pt& aEnd, int aNet, double aDrift ) const;
    void   collectLine( int aTrack, const Path& aPattern, Line& aLine ) const;
    void   finishLine( Line& aLine ) const;
    bool   oneChain( const Line& aLine, const Path& aPlain ) const;
    bool   findEnd( Line& aLine, Path& aPlain, bool aFront, double& aTuned ) const;
    Path   slice( const Line& aLine, double aFrom, double aTo ) const;
    bool   usePattern( int aPattern );
    void   makeStretches();
    double clearance() const;
    double leastRadius() const;
    double longer() const; ///< without a pattern, of the nets that are tuned
    Path   bumpPath( const Frame& aFrame, double x, int aSide, double aSpacing, double aAmplitude,
                     double aRadius, double aOffset ) const;
    double room( const TuneOptions& aOptions, double aRadius, int aStretch, double aAt, int aSide,
                 const std::vector<Bump>& aPlaced ) const;
    void   fill( const TuneOptions& aOptions, double aRadius, int aStretch, double aFrom, double aTo, int aFirstSide,
                 std::vector<Bump>& aBumps ) const;
    bool   bumpClear( int aWhich, const Frame& aFrame, int aSide, double aOffset, const Path& aPath, double aSpare ) const;
    double extra( const std::vector<Bump>& aBumps, size_t aCount, double aAmplitude, double aRadius,
                  double aSpacing ) const;
    void   build( const std::vector<Bump>& aBumps, double aAmplitude, double aRadius, TuneResult& aOut ) const;
    void   buildLine( int aWhich, const std::vector<Bump>& aBumps, double aAmplitude, double aRadius,
                      TuneResult& aOut ) const;

    const Board&                m_board;
    const DesignRules&          m_rules;
    std::unique_ptr<TrackCheck> m_check;
    std::string                 m_error;
    TuneMode                    m_mode = TuneMode::SINGLE;
    int                         m_layer = -1, m_pattern = -1;
    int                         m_selected = 0;   ///< stretch to begin with
    double                      m_width = 0.2;
    double                      m_apart = 0.0;    ///< PAIR: between the middles of both tracks
    Line                        m_line[2];        ///< the second one for PAIR; its net also for SKEW
    int                         m_lines = 1;
    Path                        m_beside;         ///< SKEW: the longer track next to the line
    std::vector<Stretch>        m_stretches;
};

/// Length of an arc track, mm.
double ArcTrackLength( const Pt& aStart, const Pt& aMid, const Pt& aEnd );

/// Write a result (one undo step): the old items go, the new ones come with KiCad's pattern.
bool ApplyTune( EditTarget& t, const TuneResult& aResult, const std::string& aLabel, std::string& aError );

} // namespace kp

#endif
