/*
 * Netloom - direct current in the copper of one net: where the voltage is lost.
 *
 * Pads that supply the net are held at one voltage, others take a current. The copper of every
 * layer (tracks, pads, zone fills) is laid on a grid of square cells; neighbours are joined by
 * the length their common side has in copper, so a straight track of any width and direction has
 * its exact resistance. Holes with a plated wall join the layers. The equations (Kirchhoff's
 * current law at every cell) are solved by conjugate gradients with a multigrid step.
 *
 * Not in it: the way back through another net, parts in series, heating by the current.
 */

#ifndef NETLOOM_COPPER_FLOW_H
#define NETLOOM_COPPER_FLOW_H

#include "copper_poly.h"
#include "mesh.h"

#include <functional>
#include <string>
#include <vector>

namespace kp
{

struct FlowLoad
{
    int    pad = -1;
    double amps = 0.0;
};

struct FlowSettings
{
    int                   net = 0;
    std::vector<int>      sources;           ///< pads the current comes from
    std::vector<FlowLoad> loads;
    double                cell = 0.0;        ///< mm, 0 = chosen from the size of the copper
    double                celsius = 20.0;    ///< of the copper
    double                plating = 0.02;    ///< mm of copper on the wall of a hole
};

struct FlowResult
{
    struct Sheet
    {
        int                layer = -1;
        double             thickness = 0.0; ///< mm
        NmPaths            copper;
        std::vector<float> drop;            ///< V below the sources by cell, NaN = no copper
        std::vector<float> density;         ///< A/mm2
    };

    struct Load
    {
        int    pad = -1;
        double amps = 0.0;
        double drop = 0.0;         ///< V
        bool   connected = false;  ///< is there copper from a source to this pad?
    };

    /// The current through the wall of one hole between two layers.
    struct Barrel
    {
        ItemType type = ItemType::VIA;
        int      index = -1;
        int      from = -1, to = -1; ///< layers
        double   amps = 0.0;
    };

    double              x0 = 0.0, y0 = 0.0, cell = 0.0; ///< mm; cell (i, j) begins at x0 + i cell, y0 + j cell
    int                 columns = 0, rows = 0;
    std::vector<Sheet>  sheets;  ///< layers that hold copper of the net, top to bottom
    std::vector<Load>   loads;   ///< as asked for
    std::vector<Barrel> barrels; ///< the largest current first
    double              amps = 0.0;
    double              watts = 0.0;
    double              maxDrop = 0.0;
    double              maxDensity = 0.0;
    double              usualDensity = 0.0; ///< all but 0.5 % of the copper stays below: the top of a colour scale
    Pt                  hottest;
    int                 hottestLayer = -1;
    int                 unknowns = 0, steps = 0;
};

/// Resistivity of copper in ohm mm.
double CopperResistivity( double aCelsius );

/// False with a message for people when nothing can be worked out. aGoOn is asked now and then;
/// false stops the work.
bool SolveCopperFlow( const Board& aBoard, const FlowSettings& aSettings, FlowResult& aResult, std::string& aError,
                      const std::function<bool()>& aGoOn = nullptr );

/// The copper of a sheet where the drop (or the density) is at least aStep / aSteps of the largest, as
/// triangles: x, y in mm, three points each. Step 0 is all copper that hangs together with a source; the
/// steps are drawn over each other. The top of the scale is maxDrop or usualDensity.
std::vector<float> FlowTriangles( const FlowResult& aResult, size_t aSheet, bool aDensity, int aStep, int aSteps );

/// The copper of a net by layer (in the order of the stack), joined to one set each.
struct NetCopper
{
    int layer = -1;
    std::vector<std::vector<Pt>> outlines; ///< mm, holes run the other way
};

std::vector<NetCopper> CopperOfNet( const Board& aBoard, int aNet );

} // namespace kp

#endif
