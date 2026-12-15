/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * The only platform dependency of the renderer: where its messages go.
 */
#ifndef NETLOOM_PLATFORM_LOG_H
#define NETLOOM_PLATFORM_LOG_H

#ifdef __ANDROID__
#include <android/log.h>
#define LOG_INFO( ... ) __android_log_print( ANDROID_LOG_INFO, "Netloom", __VA_ARGS__ )
#define LOG_ERROR( ... ) __android_log_print( ANDROID_LOG_ERROR, "Netloom", __VA_ARGS__ )
#else
#include <cstdio>
#define LOG_INFO( ... ) ( std::fprintf( stderr, __VA_ARGS__ ), std::fputc( '\n', stderr ) )
#define LOG_ERROR( ... ) LOG_INFO( __VA_ARGS__ )
#endif

#endif
