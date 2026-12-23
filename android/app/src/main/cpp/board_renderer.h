/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * OpenGL ES 3 renderer for boards and schematics, the counterpart of App/BoardRenderer.swift:
 * draw groups back to front, a stencil test so that each pixel of a layer is painted once,
 * a dimmed board with the selection redrawn brighter, the ratsnest and simple overlays.
 *
 * The setters may be called from any thread; draw() and surfaceCreated() run on the GL thread.
 */
#ifndef NETLOOM_BOARD_RENDERER_H
#define NETLOOM_BOARD_RENDERER_H

#include "kpcore.h"

#include <GLES3/gl3.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

/** Camera and surface for one frame. Zoom is in surface pixels per millimetre. */
struct FrameView
{
    int    width = 0;
    int    height = 0;
    double centerX = 0;
    double centerY = 0;
    double zoom = 1;
    double density = 2; ///< surface pixels per dp
};

/** One overlay shape, in board millimetres; sizes in dp when inDp is set, else in mm. */
struct OverlayShape
{
    enum Type
    {
        SEGMENT = 0, ///< a -> b, width (when !inDp, extra is minimum width in dp)
        DISC = 1,    ///< centre a, radius = width
        RING = 2,    ///< centre a, radius = width, line width = extra
        DIAMOND = 3  ///< centre a, radius = width
    };

    int    type = SEGMENT;
    bool   inDp = true;
    float  color[4] = { 1, 1, 1, 1 };
    double ax = 0, ay = 0, bx = 0, by = 0;
    double width = 1;
    double extra = 0;
};

/** Triangles over the board, x, y in mm, a colour for each step; the steps are drawn over each other. */
struct MapData
{
    struct Step
    {
        int   count = 0; ///< points
        float color[4] = { 1, 1, 1, 1 };
    };

    std::vector<float> points;
    std::vector<Step>  steps;
};

class BoardRenderer
{
public:
    enum UploadStatus
    {
        UPLOAD_OK = 0,
        UPLOAD_TOO_LARGE = 1,
        UPLOAD_ALLOC_FAILED = 2
    };

    void setBoard( std::shared_ptr<kp_board> aBoard );
    void setView( std::vector<uint8_t> aVisibleSlots, uint32_t aHiddenKinds, bool aRatsnest, bool aFlipped );
    /** Highlight items (or their whole nets); none when aCount is 0. */
    void setHighlight( const kp_item* aItems, int aCount, bool aWholeNet );
    /** The highlight is drawn shifted by this while a footprint is dragged. */
    void setHighlightOffset( double aX, double aY );
    void setOverlay( std::vector<OverlayShape> aShapes );
    /** The copper of a net by colour on the dimmed board; nullptr = none. */
    void setMap( std::shared_ptr<const MapData> aMap );

    void surfaceCreated();
    /** Draws one frame; returns a non-zero UploadStatus once when a board's GPU upload failed. */
    int  draw( const FrameView& aView );
    void lastUploadSizesMB( int32_t& aVertexMB, int32_t& aIndexMB ) const;

private:
    struct DrawItem
    {
        int      stencilRef;
        int      group; ///< of the board; -1: draw all indexCount indices
        float    color[4];
        size_t   indexOffset; ///< bytes
        int      indexCount;
        double   minZoom;
    };

    struct State
    {
        std::shared_ptr<kp_board> board;
        std::vector<uint8_t>      visible;
        uint32_t                  hiddenKinds = 0;
        bool                      ratsnest = true;
        bool                      flipped = false;
        bool                      hasHighlight = false;
        bool                      wholeNet = false;
        std::vector<kp_item>      items;
        std::vector<kp_range>     ranges; ///< of the highlighted items, read on the caller's thread
        double                    offsetX = 0, offsetY = 0;
        std::vector<OverlayShape> overlay;
        std::shared_ptr<const MapData> map;
        int                       boardSerial = 0;
        int                       listSerial = 0;      ///< visibility or side changed
        int                       highlightSerial = 0;
    };

    int  sortKey( int aSlot ) const;
    bool slotShown( int aSlot ) const;
    void updateRanges(); ///< with m_mutex held
    void upload();
    void rebuildDrawList();
    void rebuildHighlight();
    void rebuildRatsnest( const FrameView& aView );
    void setUniforms( double aSx, double aSy, double aOx, double aOy, const float* aColor );
    void drawVertices( const std::vector<float>& aVerts, const float* aColor );
    void drawOverlay( const FrameView& aView );
    void drawMap( double aSx, double aSy, double aOx, double aOy );

    std::mutex m_mutex;
    State      m_next; ///< written by the app
    State      m_now;  ///< used by the GL thread

    // GL thread only
    std::vector<kp_slot_info> m_slots;
    std::vector<kp_group>     m_groups;
    std::vector<DrawItem>     m_drawList;
    std::vector<DrawItem>     m_highlightList;
    std::vector<uint32_t>     m_runs; ///< what to draw of a group, kept to save memory allocations
    float                     m_background[4] = { 0, 16.0f / 255, 35.0f / 255, 1 };

    GLuint m_program = 0;
    GLint  m_uScale = -1, m_uOffset = -1, m_uColor = -1;
    GLuint m_vertexBuffer = 0, m_indexBuffer = 0, m_highlightBuffer = 0, m_quadBuffer = 0;
    GLuint m_ratsnestBuffer = 0, m_streamBuffer = 0, m_mapBuffer = 0;
    std::shared_ptr<const MapData> m_mapInBuffer;
    int    m_ratsnestVertices = 0;
    double m_ratsnestZoom = 0;
    bool   m_hasMesh = false;
    bool   m_reload = true; ///< new surface: upload everything again
    int    m_uploadStatus = UPLOAD_OK;
    int    m_errorReportedSerial = 0;
    int32_t m_vertexMB = 0;
    int32_t m_indexMB = 0;
};

#endif
