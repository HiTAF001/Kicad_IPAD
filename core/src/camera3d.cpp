/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The camera of the 3D view, see camera3d.h.
 */
#include "camera3d.h"

#include <algorithm>
#include <cmath>

namespace kp
{

namespace
{

constexpr double RAD = 3.14159265358979323846 / 180;

/// Half the screen height at distance 1.
const double TAN_HALF = std::tan( Camera3D::FOV / 2 * RAD );

double dot( const double a[3], const double b[3] )
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

} // namespace


void Camera3D::Axes( double aRight[3], double aUp[3], double aBack[3] ) const
{
    double cy = std::cos( yaw * RAD ), sy = std::sin( yaw * RAD );
    double cp = std::cos( pitch * RAD ), sp = std::sin( pitch * RAD );

    aRight[0] = cy;
    aRight[1] = sy;
    aRight[2] = 0;

    // away from the viewer along the board: (-sy, cy, 0)
    aBack[0] = cp * sy;
    aBack[1] = -cp * cy;
    aBack[2] = sp;

    aUp[0] = -sp * sy;
    aUp[1] = sp * cy;
    aUp[2] = cp;
}


void Camera3D::Eye( double aEye[3] ) const
{
    double right[3], up[3], back[3];
    Axes( right, up, back );

    for( int k = 0; k < 3; ++k )
        aEye[k] = target[k] + back[k] * distance;
}


void Camera3D::Fit( const float aMin[3], const float aMax[3], double aAspect )
{
    double right[3], up[3], back[3];
    Axes( right, up, back );

    double half[3];

    for( int k = 0; k < 3; ++k )
    {
        target[k] = ( double( aMin[k] ) + aMax[k] ) / 2;
        half[k] = ( double( aMax[k] ) - aMin[k] ) / 2;
    }

    double tanX = TAN_HALF * std::max( 0.05, aAspect ), need = 1;

    // every corner of the box inside the opening, with a margin
    for( int corner = 0; corner < 8; ++corner )
    {
        double p[3];

        for( int k = 0; k < 3; ++k )
            p[k] = corner >> k & 1 ? half[k] : -half[k];

        double x = std::fabs( dot( p, right ) ), y = std::fabs( dot( p, up ) ), z = dot( p, back );
        need = std::max( { need, z + x * 1.08 / tanX, z + y * 1.08 / TAN_HALF } );
    }

    distance = need;
}


void Camera3D::Orbit( double aDx, double aDy )
{
    yaw = std::fmod( yaw - aDx * 220, 360.0 );
    pitch = std::clamp( pitch + aDy * 220, -90.0, 90.0 );
}


void Camera3D::Pan( double aDx, double aDy )
{
    double right[3], up[3], back[3];
    Axes( right, up, back );

    double scale = 2 * TAN_HALF * distance;

    for( int k = 0; k < 3; ++k )
        target[k] += ( -right[k] * aDx + up[k] * aDy ) * scale;
}


void Camera3D::Zoom( double aFactor, double aX, double aY, double aSceneSize )
{
    double before = distance;
    distance = std::clamp( distance / std::clamp( aFactor, 0.01, 100.0 ), 1.0, std::max( 10.0, aSceneSize * 12 ) );

    double right[3], up[3], back[3];
    Axes( right, up, back );

    double moved = 2 * TAN_HALF * ( before - distance );

    for( int k = 0; k < 3; ++k )
        target[k] += ( right[k] * aX - up[k] * aY ) * moved;
}


void Camera3D::ViewProjection( const float aMin[3], const float aMax[3], double aAspect, bool aDepthZeroToOne,
                               float aOut[16] ) const
{
    double right[3], up[3], back[3], eye[3];
    Axes( right, up, back );
    Eye( eye );

    // the nearest and the furthest corner of the box
    double nearest = 1e30, furthest = -1e30;

    for( int corner = 0; corner < 8; ++corner )
    {
        double p[3];

        for( int k = 0; k < 3; ++k )
            p[k] = eye[k] - ( corner >> k & 1 ? aMax[k] : aMin[k] );

        double depth = dot( p, back );
        nearest = std::min( nearest, depth );
        furthest = std::max( furthest, depth );
    }

    double far = std::max( furthest * 1.01 + 1, 2.0 );
    double near = std::clamp( nearest * 0.99 - 0.5, far / 4000, far / 2 );

    double sy = 1 / TAN_HALF, sx = sy / std::max( 0.05, aAspect );
    double a = aDepthZeroToOne ? -far / ( far - near ) : -( far + near ) / ( far - near );
    double b = aDepthZeroToOne ? -far * near / ( far - near ) : -2 * far * near / ( far - near );

    for( int c = 0; c < 4; ++c )
    {
        double x = c < 3 ? right[c] : -dot( right, eye );
        double y = c < 3 ? up[c] : -dot( up, eye );
        double z = c < 3 ? back[c] : -dot( back, eye );

        aOut[c * 4] = float( x * sx );
        aOut[c * 4 + 1] = float( y * sy );
        aOut[c * 4 + 2] = float( z * a + ( c == 3 ? b : 0 ) );
        aOut[c * 4 + 3] = float( -z );
    }
}


int Camera3D::FaceInSight( double aThickness ) const
{
    double eye[3];
    Eye( eye );
    return eye[2] > aThickness ? 1 : eye[2] < 0 ? -1 : 0;
}


void Light3D::KeyDirection( const Camera3D& aCamera, double aOut[3] )
{
    double right[3], up[3], back[3];
    aCamera.Axes( right, up, back );

    // from above when the viewer is above the board, from below when below it
    const double w[3] = { -0.45, 0.65 * std::clamp( aCamera.pitch / 30, -1.0, 1.0 ), 0.61 };
    const double length = std::sqrt( w[0] * w[0] + w[1] * w[1] + w[2] * w[2] );

    for( int k = 0; k < 3; ++k )
        aOut[k] = ( w[0] * right[k] + w[1] * up[k] + w[2] * back[k] ) / length;
}

} // namespace kp
