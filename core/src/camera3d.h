/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The camera of the 3D view, shared by all apps: it circles a point and always keeps the
 * board's normal upright on the screen. World frame as in scene3d.h.
 */
#ifndef NETLOOM_CAMERA3D_H
#define NETLOOM_CAMERA3D_H

namespace kp
{

struct Camera3D
{
    double target[3] = { 0, 0, 0 };
    double yaw = 0;        ///< degrees; 0: board X points right
    double pitch = 90;     ///< degrees; 90 = from above the front side, -90 = from below
    double distance = 100; ///< from the eye to the target, mm

    static constexpr double FOV = 30; ///< vertical opening, degrees

    /// Unit vectors of the screen: right, up, and towards the viewer.
    void Axes( double aRight[3], double aUp[3], double aBack[3] ) const;
    void Eye( double aEye[3] ) const;

    /// Looks at the whole box from the present direction. aAspect = width / height.
    void Fit( const float aMin[3], const float aMax[3], double aAspect );

    /// Turns the board; aDx, aDy = finger movement in screen heights (Y down).
    void Orbit( double aDx, double aDy );

    /// Moves the board with the finger: the target plane follows it exactly.
    void Pan( double aDx, double aDy );

    /// aFactor > 1 comes closer; the point (aX, aY) of the screen stays where it is (screen
    /// heights from the centre, Y down).
    void Zoom( double aFactor, double aX, double aY, double aSceneSize );

    /// World -> clip space, column-major. aDepthZeroToOne: Metal, else OpenGL's -1..1. Near and far
    /// planes are put around the box.
    void ViewProjection( const float aMin[3], const float aMax[3], double aAspect, bool aDepthZeroToOne,
                         float aOut[16] ) const;

    /// Which board face is in sight: 1 = front, -1 = back, 0 = exactly from the side.
    int FaceInSight( double aThickness ) const;
};

/// Brightness of a surface with normal aNormal as the shaders compute it (0..1 and the highlight).
/// aBack = unit vector to the viewer, aUp and aRight = the screen's axes.
struct Light3D
{
    static constexpr double AMBIENT = 0.42;
    static constexpr double KEY = 0.42;   ///< from the upper left behind the viewer
    static constexpr double HEAD = 0.22;  ///< from the viewer
    static constexpr double GLOSS = 0.14;
    static constexpr double SHININESS = 24;

    /// Unit vector to the key light.
    static void KeyDirection( const Camera3D& aCamera, double aOut[3] );
};

} // namespace kp

#endif
