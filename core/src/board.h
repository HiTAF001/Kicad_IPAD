/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Lightweight board model. All coordinates are in millimetres, board frame, Y axis pointing
 * down (same as KiCad). Angles are degrees, KiCad convention (positive = counter-clockwise on
 * screen).
 */
#ifndef NETLOOM_BOARD_H
#define NETLOOM_BOARD_H

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "stackup.h"

namespace kp
{

struct Pt
{
    double x = 0.0;
    double y = 0.0;

    Pt() = default;
    Pt( double aX, double aY ) :
            x( aX ),
            y( aY )
    {
    }

    Pt operator+( const Pt& o ) const { return { x + o.x, y + o.y }; }
    Pt operator-( const Pt& o ) const { return { x - o.x, y - o.y }; }
    Pt operator*( double s ) const { return { x * s, y * s }; }
};

using Path = std::vector<Pt>;

struct BBox
{
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;

    bool valid() const { return minX <= maxX && minY <= maxY; }

    void add( const Pt& p )
    {
        if( p.x < minX ) minX = p.x;
        if( p.y < minY ) minY = p.y;
        if( p.x > maxX ) maxX = p.x;
        if( p.y > maxY ) maxY = p.y;
    }

    void add( const Pt& p, double r )
    {
        add( Pt( p.x - r, p.y - r ) );
        add( Pt( p.x + r, p.y + r ) );
    }

    void add( const BBox& b )
    {
        if( b.valid() )
        {
            add( Pt( b.minX, b.minY ) );
            add( Pt( b.maxX, b.maxY ) );
        }
    }
};

/// KiCad rotation: positive angle = counter-clockwise on a Y-down screen.
Pt RotatePt( const Pt& p, double aDeg );
Pt RotatePt( const Pt& p, const Pt& aCenter, double aDeg );

enum class LayerKind : uint8_t
{
    COPPER,
    SILK,
    MASK,
    PASTE,
    ADHES,
    FAB,
    COURTYARD,
    EDGE,
    MARGIN,
    USER
};

struct Layer
{
    std::string canonical;  ///< e.g. "F.Cu"
    std::string display;    ///< user name if any, e.g. "top_layer"
    std::string fileName;   ///< name items use for this layer in the file (custom in KiCad 4/5)
    LayerKind   kind = LayerKind::USER;
    int         side = 0;          ///< -1 = back, +1 = front, 0 = neither / inner
    int         copperOrder = -1;  ///< 0 = F.Cu, 1..n = inner, last = B.Cu (copper only)
    int         sortKey = 0;       ///< draw order when viewed from the front (low = first)
    std::array<float, 4> color { 0.8f, 0.8f, 0.8f, 1.0f };
    bool        defaultVisible = true;
};

enum class ShapeType : uint8_t
{
    SEGMENT,
    ARC,
    CIRCLE,
    RECT,
    POLY,
    BEZIER
};

struct Shape
{
    ShapeType type = ShapeType::SEGMENT;
    Pt        start, mid, end; ///< SEGMENT/RECT: start,end; ARC: start,mid,end; CIRCLE: start=center, end=point
    Pt        c1, c2;          ///< bezier control points
    Path      poly;            ///< POLY outline (arcs already flattened)
    double    width = 0.0;     ///< stroke width (0 = no stroke)
    double    radius = 0.0;    ///< rectangle corner radius
    bool      filled = false;
    bool      decoration = false; ///< part of a dimension or target marker, not real geometry
    bool      clear = false;      ///< Gerber clear polarity: erases what is under it on its layer
    int       layer = -1;
    int       net = 0;            ///< copper graphics may carry a net (KiCad 8 and later)
    int       footprint = -1;
    int         docItem = -1; ///< index of the top-level file item this came from
    int         docChild = -1; ///< argument of the footprint it is in the file, -1 for a board item
};

enum class HAlign : int8_t { LEFT = -1, CENTER = 0, RIGHT = 1 };
enum class VAlign : int8_t { TOP = -1, CENTER = 0, BOTTOM = 1 };

struct Text
{
    std::string text;        ///< raw text (variables unresolved)
    Pt          pos;
    double      angle = 0.0; ///< draw rotation, degrees
    double      sizeX = 1.0; ///< glyph width
    double      sizeY = 1.0; ///< glyph height
    double      thickness = 0.0;
    double      lineSpacing = 1.0;
    bool        bold = false;
    bool        italic = false;
    bool        mirror = false;
    bool        visible = true;
    bool        keepUpright = false;
    bool        knockout = false;
    HAlign      hAlign = HAlign::CENTER;
    VAlign      vAlign = VAlign::CENTER;
    int         layer = -1;
    int         footprint = -1;
    bool        hasFace = false;
    /// Outline-font glyph polygons cached by KiCad (absolute coords); each entry:
    /// [0] = outline, [1..] = holes.
    std::vector<std::vector<Path>> renderCache;
    int         docItem = -1; ///< index of the top-level file item this came from
    int         docChild = -1; ///< argument of the footprint it is in the file, -1 for a board item
};

enum class PadAttr : uint8_t { PTH, SMD, CONN, NPTH };
enum class PadShape : uint8_t { CIRCLE, RECT, OVAL, TRAPEZOID, ROUNDRECT, CHAMFERED_RECT, CUSTOM };

/// How a zone joins a pad of its net (the numbers are those of the file's "zone_connect").
enum class PadConnection : int8_t
{
    INHERITED = -1, ///< pads and footprints: ask the footprint, then the zone
    NONE = 0,
    THERMAL = 1,
    FULL = 2,
    THT_THERMAL = 3 ///< thermal for plated holes, solid for the others
};

enum ChamferCorner : uint8_t
{
    CHAMFER_TOP_LEFT = 1,
    CHAMFER_TOP_RIGHT = 2,
    CHAMFER_BOTTOM_LEFT = 4,
    CHAMFER_BOTTOM_RIGHT = 8
};

struct PadGeom
{
    PadShape shape = PadShape::CIRCLE;
    Pt       size { 1.0, 1.0 };
    Pt       offset;              ///< shape offset from hole, pad-local frame
    Pt       delta;               ///< trapezoid rect_delta
    double   rratio = 0.25;
    double   chamferRatio = 0.0;
    uint8_t  chamferCorners = 0;
    PadShape anchor = PadShape::CIRCLE; ///< custom pad anchor shape (CIRCLE or RECT)
    bool     hullInZones = false;       ///< zones keep clear of the custom shape's convex hull
    std::vector<Shape> primitives;      ///< custom pad primitives, pad-local frame
};

struct Pad
{
    std::string number;
    PadAttr     attr = PadAttr::SMD;
    Pt          pos;          ///< board frame
    double      angle = 0.0;  ///< board frame orientation
    PadGeom     geom;         ///< default (F.Cu / all layers) geometry
    std::vector<std::pair<int, PadGeom>> layerGeom; ///< per-layer overrides (padstacks)
    int         innerGeom = -1; ///< index in layerGeom used for all inner layers (front_inner_back)
    std::vector<int> layers;
    Pt          drill;        ///< drill size (x,y); 0 = no hole
    bool        drillOval = false;
    int         net = 0;
    int         footprint = -1;
    std::string pinFunction;
    std::string pinType;
    std::string uuid;         ///< "(uuid ...)" or "(tstamp ...)", empty in KiCad 4/5 files
    double      localClearance = -1.0; ///< pad clearance override, -1 = none
    double      maskMargin = NAN;      ///< solder mask expansion override (NaN = inherit)
    double      pasteMargin = NAN;     ///< solder paste margin override
    double      pasteRatio = NAN;      ///< solder paste margin ratio override
    bool        castellated = false;
    bool        removeUnused = false;  ///< no copper on layers where nothing connects
    bool        keepEnd = false;       ///< ...except the outer layers
    std::vector<int> zoneLayers;       ///< layers on which the last zone fill joined it to a zone
    PadConnection zoneConnect = PadConnection::INHERITED;
    double      thermalGap = -1.0;     ///< own thermal relief gap, -1 = the zone's
    double      thermalWidth = -1.0;   ///< own thermal spoke width, -1 = the zone's
    double      thermalAngle = NAN;    ///< direction of the spokes, NaN = 45 for round pads, else 90
    double      dieLength = 0.0;       ///< way inside the package, for length rules
    int         docItem = -1; ///< index of the top-level file item this came from
};

struct Track
{
    Pt     start, end;
    double width = 0.2;
    int    layer = -1;
    int    net = 0;
    std::string uuid;
    int         docItem = -1; ///< index of the top-level file item this came from
    bool        tuning = false; ///< part of a KiCad tuning pattern (a "generated" group)
    bool        locked = false;
};

struct ArcTrack
{
    Pt     start, mid, end;
    double width = 0.2;
    int    layer = -1;
    int    net = 0;
    std::string uuid;
    int         docItem = -1; ///< index of the top-level file item this came from
    bool        tuning = false; ///< part of a KiCad tuning pattern (a "generated" group)
};

enum class ViaType : uint8_t { THROUGH, BLIND, BURIED, MICRO };

struct Via
{
    Pt      pos;
    double  size = 0.6;
    double  drill = 0.3;
    int     layerA = -1;
    int     layerB = -1;
    ViaType type = ViaType::THROUGH;
    std::vector<std::pair<int, double>> sizeOverride; ///< per-layer size (padstack)
    double  innerSize = 0.0;
    int     net = 0;
    bool    removeUnused = false; ///< no copper on layers where nothing connects
    bool    keepEnd = false;      ///< ...except its outer layers
    std::vector<int> zoneLayers;  ///< layers on which the last zone fill joined it to a zone
    int8_t  tentFront = -1;       ///< covered by solder mask: 1 yes, 0 no, -1 board default
    int8_t  tentBack = -1;
    std::string uuid;
    int         docItem = -1; ///< index of the top-level file item this came from
};

struct ZoneFill
{
    int               layer = -1;
    std::vector<Path> polys; ///< each filled_polygon (KiCad stores them "fractured", no holes)
};

struct Zone
{
    /// A copper zone that was drawn but never filled: outputs would miss its copper.
    bool NeedsFill() const { return !keepout && !teardrop && !filled && fills.empty(); }

    enum class Smoothing : uint8_t { NONE, CHAMFER, FILLET };
    enum class Islands : uint8_t { ALWAYS, NEVER, BELOW_AREA }; ///< which unconnected pieces go

    int                   net = 0;
    std::string           netName;
    std::vector<int>      layers;
    bool                  keepout = false;
    bool                  keepoutCopper = false; ///< rule area that keeps zone fills out
    bool                  keepoutTracks = false; ///< rule area that keeps tracks out
    std::string           name;
    std::string           uuid;
    Path                  outline;
    std::vector<Path>     holes;         ///< cutouts of the outline
    int                   priority = 0;  ///< the higher one is filled first
    bool                  teardrop = false;
    bool                  filled = false; ///< the file says it is filled
    PadConnection         padConnection = PadConnection::THERMAL;
    double                thermalGap = 0.5;
    double                thermalWidth = 0.5;
    Smoothing             smoothing = Smoothing::NONE;
    double                smoothingRadius = 0.0;
    Islands               islands = Islands::ALWAYS;
    double                islandAreaMin = 10.0;  ///< mm2
    bool                  hatch = false;         ///< a grid instead of solid copper
    double                hatchThickness = 1.0;
    double                hatchGap = 1.5;
    double                hatchAngle = 0.0;
    int                   hatchSmoothing = 0;    ///< 0 none, 1 chamfer, 2 and 3 round
    double                hatchSmoothingValue = 0.1;
    double                hatchMinHoleArea = 0.3; ///< part of a full hole
    std::vector<ZoneFill> fills;
    int                   footprint = -1;
    double                minThickness = 0.0;
    bool                  strokeFill = false; ///< legacy zones: fill outlines drawn with min width
    double                localClearance = -1.0; ///< zone clearance, -1 = none
    int         docItem = -1; ///< index of the top-level file item this came from
};

/// A KiCad length tuning pattern (KiCad 8 and later, "generated"): the tracks and arcs that
/// replace a plain line.
struct TuningPattern
{
    Path                     baseLine;    ///< the plain line
    Path                     baseLineCoupled; ///< pairs: the other net's line beside it
    int                      layer = -1;
    std::string              mode;        ///< "single", "diff_pair" or "diff_pair_skew"
    std::vector<std::string> members;     ///< uuids
    double                   minAmplitude = 0.2, maxAmplitude = 1.0, spacing = 0.6;
    int                      cornerPercent = 80;
    bool                     singleSided = false;
    bool                     left = false; ///< the side it begins on
    int                      docItem = -1; ///< index of the top-level file item this came from
};

/// A 3D model of a footprint, as the file refers to it.
struct ModelRef
{
    std::string path;                ///< "${KICAD10_3DMODEL_DIR}/Package_SO.3dshapes/SOIC-8_3.9x4.9mm_P1.27mm.step"
    double      offset[3] = { 0, 0, 0 }; ///< mm, in the model frame (Y up, Z out of the board)
    double      scale[3] = { 1, 1, 1 };
    double      rotate[3] = { 0, 0, 0 }; ///< degrees
    bool        hidden = false;
};

/// A model file kept inside the board (KiCad 9 and later).
struct EmbeddedModel
{
    std::string name; ///< "X.step", referred to as "kicad-embed://X.step"
    std::string data; ///< as KiCad packs it (zstd)
};

struct Footprint
{
    std::string libId;
    std::string reference;
    std::string value;
    Pt          pos;
    double      angle = 0.0;
    bool        back = false;
    int         layer = -1;
    int         padCount = 0;
    std::unordered_map<std::string, std::string> fields;
    std::vector<std::string> attrs;
    double      localClearance = -1.0;          ///< clearance override for its pads, -1 = none
    PadConnection zoneConnect = PadConnection::INHERITED; ///< for its pads
    double      maskMargin = NAN, pasteMargin = NAN, pasteRatio = NAN; ///< overrides for its pads
    std::vector<std::string> netTieGroups;      ///< e.g. "1,2": pads allowed to short
    std::string path;                           ///< "(path ...)": the symbol it belongs to, "/sheet uuids.../symbol uuid"
    BBox        localBox; ///< outline in the footprint frame (rotate by -angle around pos)
    std::vector<ModelRef> models;
    int         docItem = -1; ///< index of the top-level file item this came from
};

struct BoardStats
{
    int    footprints = 0;
    int    pads = 0;
    int    tracks = 0;
    int    arcs = 0;
    int    vias = 0;
    int    zones = 0;
    int    keepouts = 0;
    int    nets = 0;
    int    copperLayers = 0;
    int    graphics = 0;
    int    texts = 0;
    int    holes = 0;
    double widthMM = 0.0;
    double heightMM = 0.0;
};

/// Design rules stored in KiCad 4/5 board files (KiCad 6+ keeps them in the .kicad_pro).
struct LegacyRules
{
    struct NetClass
    {
        std::string              name;
        double                   clearance = -1, trackWidth = -1, viaDiameter = -1, viaDrill = -1;
        double                   uviaDiameter = -1, uviaDrill = -1;
        std::vector<std::string> nets;
    };

    std::vector<NetClass> netClasses;
    double traceMin = -1, viaMinSize = -1, viaMinDrill = -1, uviaMinSize = -1, uviaMinDrill = -1;
    double holeToHoleMin = -1, traceClearance = -1, edgeWidth = -1;
};

struct ProjectPage;

class Board
{
public:
    int         version = 0;
    std::string generator;
    std::string generatorVersion;
    std::map<std::string, std::string> titleBlock;
    std::string paper = "A4";               ///< KiCad page size name
    double      paperW = 297.0, paperH = 210.0; ///< mm, after portrait
    std::shared_ptr<const ProjectPage> page; ///< drawing sheet of the project, may be null
    double      thickness = 1.6;

    std::vector<Layer>     layers;
    std::vector<std::string> nets; ///< index = internal net id, 0 = no net
    std::vector<int>         netCode; ///< file net number per internal net (-1 = none)
    bool                     netTable = false; ///< top-level "(net N name)" declarations present

    std::vector<Footprint> footprints;
    std::vector<Pad>       pads;
    std::vector<Track>     tracks;
    std::vector<ArcTrack>  arcs;
    std::vector<TuningPattern> tuningPatterns;
    std::vector<Via>       vias;
    std::vector<Zone>      zones;
    std::vector<Shape>     shapes;
    std::vector<Text>      texts;
    std::vector<char>      lockedItems; ///< top-level file item (docItem) -> 1 if locked in KiCad
    bool                   footprintFile = false; ///< one footprint's own file: its pads, texts and
                                                  ///< graphics are items of their own (LoadFootprintFile)

    std::vector<EmbeddedModel> embeddedModels;

    std::vector<std::string> warnings;
    LegacyRules              legacyRules;
    Stackup                  stackup;     ///< from the file, else KiCad's default

    // fabrication setup
    double padToMask = 0.0;          ///< default solder mask expansion
    double maskMinWidth = 0.0;       ///< mask webs thinner than this are left out (openings merge)
    double padToPaste = 0.0;         ///< default solder paste margin
    double padToPasteRatio = 0.0;    ///< default solder paste margin ratio
    bool   viasTentedFront = true;   ///< vias covered by solder mask (board default)
    bool   viasTentedBack = true;
    Pt     auxOrigin;                ///< drill/place file origin
    bool   hasAuxOrigin = false;

    /// Copper layer indices in stack order (F.Cu first, B.Cu last).
    std::vector<int> copperStack;

    int  LayerIndex( const std::string& aName ) const;
    BBox OutlineBBox() const;    ///< bounding box of Edge.Cuts (invalid if none)
    BBox ContentBBox() const;    ///< bounding box of all geometry
    BoardStats Stats() const;

    /// Compute derived data after parsing (footprint boxes).
    void Finalize();

    /// Resolve ${VAR} references in a text owned by footprint aFootprint (or -1).
    std::string ResolveText( const std::string& aText, int aFootprint, int aLayer ) const;

    // lookup tables used by the parser
    std::unordered_map<std::string, int> layerByName;
    std::unordered_map<int, int>         netByNumber;
    std::unordered_map<std::string, int> netByName;
};

/// Kind, side, colour and draw order of a canonical KiCad layer name ("F.Cu", "In2.Cu",
/// "B.SilkS", "Edge.Cuts", "User.1" ...). Returns false for unknown names.
bool DescribeLayer( const std::string& aCanonical, Layer& aLayer );

/// A net name as people read it: KiCad's escapes ({slash}, {colon}, ...) turned back into
/// the characters they stand for.
std::string DisplayNetName( const std::string& aName );

/// Order the copper layers (F.Cu first, B.Cu last) and fill copperStack / copperOrder.
void FinishLayerStack( Board& aBoard );

/// Parse a .kicad_pcb (KiCad 4 .. 11) from memory. Throws kp::ParseError on fatal errors.
void LoadBoard( Board& aBoard, const char* aData, size_t aLen );

/// Parse a .kicad_mod file as an empty board that holds only the footprint, at the origin. docItem
/// of its pads, texts, graphics and zones is the n-th list in the file. Throws kp::ParseError.
void LoadFootprintFile( Board& aBoard, const char* aData, size_t aLen );

/// Approximate an arc through three points as a polyline (including both ends).
void ArcToPoints( Path& aOut, const Pt& aStart, const Pt& aMid, const Pt& aEnd, double aMaxErr );

/// Approximate an arc given center, start point and sweep (degrees, KiCad sense).
void ArcToPointsCenter( Path& aOut, const Pt& aCenter, const Pt& aStart, double aSweepDeg,
                        double aMaxErr );

/// Number of segments for a full circle of radius aRadius with max error aMaxErr.
int CircleSegments( double aRadius, double aMaxErr );

} // namespace kp

#endif
