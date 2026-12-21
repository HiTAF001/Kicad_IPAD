/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * Draws a kp_scene3d with OpenGL ES 3, following the recipe in kpcore.h: the board face painted
 * in order with the stencil buffer, then the board's walls and the parts with a depth buffer.
 * Parts with the same model are drawn in one instanced call.
 */
#ifndef NETLOOM_SCENE_RENDERER_H
#define NETLOOM_SCENE_RENDERER_H

#include "kpcore.h"

#include <GLES3/gl3.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class SceneRenderer
{
public:
    /** Any thread; the scene is uploaded with the next frame. Null = draw only the background. */
    void setScene( std::shared_ptr<const kp_scene3d> aScene );
    /** Any thread: the board footprints whose parts are drawn highlighted. */
    void setSelected( std::vector<int32_t> aFootprints );

    void surfaceCreated();
    /** False once when the graphics memory was not enough for a new scene. */
    bool draw( int aWidth, int aHeight, const kp_camera3d& aCamera );

private:
    struct Batch
    {
        size_t  indexOffset = 0; ///< bytes
        int     indexCount = 0;
        size_t  instanceOffset = 0; ///< bytes
        size_t  firstInstance = 0;  ///< in m_instanceFootprints
        int     instanceCount = 0;
        bool    translucent = false;
    };

    bool upload();
    void bindInstances( const Batch& aBatch );

    std::mutex                        m_mutex;
    std::shared_ptr<const kp_scene3d> m_next;
    bool                              m_changed = false;
    std::vector<int32_t>              m_nextSelected;
    bool                              m_selectedChanged = false;

    // GL thread only
    std::shared_ptr<const kp_scene3d> m_scene;
    std::vector<kp_face_pass>         m_passes[2]; ///< front, back
    std::vector<Batch>                m_batches;
    std::vector<int32_t>              m_instanceFootprints; ///< in the order of the instance buffer
    std::vector<int32_t>              m_selected;

    GLuint m_flatProgram = 0, m_solidProgram = 0, m_backProgram = 0;
    GLuint m_flatVao = 0, m_solidVao = 0, m_emptyVao = 0;
    GLuint m_flatVertices = 0, m_flatIndices = 0;
    GLuint m_solidVertices = 0, m_solidIndices = 0, m_instances = 0, m_tints = 0;

    void uploadTints();
};

#endif
