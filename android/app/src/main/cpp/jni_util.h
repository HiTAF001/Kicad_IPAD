/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * Shared JNI helpers: handle casts, board shared_ptr ownership, robust UTF-8/UTF-16 conversion,
 * array packing, edit error handling and RAII wrappers for byte buffers and file sets.
 */
#ifndef NETLOOM_JNI_UTIL_H
#define NETLOOM_JNI_UTIL_H

#include "kpcore.h"

#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#define JNI_FN( type, name ) extern "C" JNIEXPORT type JNICALL Java_io_github_hitaf001_netloom_core_NativeCore_##name

using BoardPtr = std::shared_ptr<kp_board>;

namespace jni
{

template <typename T>
inline T* ptr( jlong aHandle )
{
    return reinterpret_cast<T*>( static_cast<intptr_t>( aHandle ) );
}

template <typename T>
inline jlong handle( T* aPtr )
{
    return static_cast<jlong>( reinterpret_cast<intptr_t>( aPtr ) );
}

inline BoardPtr boardShared( jlong aHandle )
{
    BoardPtr* box = ptr<BoardPtr>( aHandle );
    return box ? *box : BoardPtr{};
}

inline kp_board* boardPtr( jlong aHandle )
{
    BoardPtr* box = ptr<BoardPtr>( aHandle );
    return box ? box->get() : nullptr;
}

/** The pack behind a handle of libpackOpen (jni_library.cpp); null for 0. */
kp_libpack* libpackPtr( jlong aHandle );

void  throwNetloom( JNIEnv* aEnv, const char* aMessage );
jlong wrap( JNIEnv* aEnv, kp_board* aBoard, const char* aError,
            const char* aFallback = "The file could not be opened." );

template <typename Fn>
inline void edit( JNIEnv* aEnv, Fn&& aFn )
{
    char error[512] = "";

    if( aFn( error, sizeof( error ) ) == 0 )
        throwNetloom( aEnv, error[0] ? error : "The edit could not be made." );
}

jstring     toJString( JNIEnv* aEnv, const char* aText );
jstring     toJString( JNIEnv* aEnv, const char* aData, size_t aLength );
std::string fromJString( JNIEnv* aEnv, jstring aString );

jbyteArray   toJByteArray( JNIEnv* aEnv, const void* aData, size_t aLength );
jintArray    toJIntArray( JNIEnv* aEnv, const int32_t* aData, size_t aCount );
jintArray    toJIntArray( JNIEnv* aEnv, const std::vector<int32_t>& aData );
jdoubleArray toJDoubleArray( JNIEnv* aEnv, const double* aData, size_t aCount );
jdoubleArray toJDoubleArray( JNIEnv* aEnv, const std::vector<double>& aData );
jfloatArray  toJFloatArray( JNIEnv* aEnv, const float* aData, size_t aCount );
jfloatArray  toJFloatArray( JNIEnv* aEnv, const std::vector<float>& aData );
jobjectArray toJStringArray( JNIEnv* aEnv, const std::vector<std::string>& aStrings );

std::vector<uint8_t>     fromJByteArrayU8( JNIEnv* aEnv, jbyteArray aArray );
std::vector<int32_t>     fromJIntArray( JNIEnv* aEnv, jintArray aArray );
std::vector<double>      fromJDoubleArray( JNIEnv* aEnv, jdoubleArray aArray );
std::vector<float>       fromJFloatArray( JNIEnv* aEnv, jfloatArray aArray );
std::vector<std::string> fromJStringArray( JNIEnv* aEnv, jobjectArray aArray );

bool                 readItem( JNIEnv* aEnv, jintArray aArray, kp_item& aOut );
std::vector<kp_item> readItems( JNIEnv* aEnv, jintArray aArray );
jintArray            writeItems( JNIEnv* aEnv, const kp_item* aItems, size_t aCount );

int32_t argb( float aR, float aG, float aB, float aA );

/** Read-only RAII view over a Java ByteArray. A null array yields data() == nullptr, size() == 0. */
class ByteView
{
public:
    ByteView( JNIEnv* aEnv, jbyteArray aArray );
    ~ByteView();

    ByteView( const ByteView& ) = delete;
    ByteView& operator=( const ByteView& ) = delete;

    const char* data() const { return m_data; }
    size_t      size() const { return m_size; }
    bool        empty() const { return m_data == nullptr || m_size == 0; }
    bool        isNull() const { return m_array == nullptr; }

private:
    JNIEnv*     m_env = nullptr;
    jbyteArray  m_array = nullptr;
    jbyte*      m_raw = nullptr;
    const char* m_data = nullptr;
    size_t      m_size = 0;
};

/** RAII wrapper around kp_fab_input built from parallel Java name and data arrays. */
class FileSet
{
public:
    /** aKeepEmpty: files without content are part of it, too. */
    FileSet( JNIEnv* aEnv, jobjectArray aNames, jobjectArray aDatas, bool aKeepEmpty = false );
    ~FileSet();

    FileSet( const FileSet& ) = delete;
    FileSet& operator=( const FileSet& ) = delete;

    const kp_fab_input* get() const { return m_input; }
    kp_fab_input*       get() { return m_input; }
    /** Negative root uses kp_sch_guess_root(), falling back to 0. */
    int32_t             root( int32_t aRoot ) const;

private:
    kp_fab_input* m_input = nullptr;
};

} // namespace jni

#endif
