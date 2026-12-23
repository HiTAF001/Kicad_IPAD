/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 */
#include "jni_util.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace jni
{

namespace
{

void appendUtf8( std::string& aOut, uint32_t aCp )
{
    if( aCp < 0x80 )
    {
        aOut.push_back( static_cast<char>( aCp ) );
    }
    else if( aCp < 0x800 )
    {
        aOut.push_back( static_cast<char>( 0xC0 | ( aCp >> 6 ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( aCp & 0x3F ) ) );
    }
    else if( aCp < 0x10000 )
    {
        aOut.push_back( static_cast<char>( 0xE0 | ( aCp >> 12 ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( ( aCp >> 6 ) & 0x3F ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( aCp & 0x3F ) ) );
    }
    else
    {
        aOut.push_back( static_cast<char>( 0xF0 | ( aCp >> 18 ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( ( aCp >> 12 ) & 0x3F ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( ( aCp >> 6 ) & 0x3F ) ) );
        aOut.push_back( static_cast<char>( 0x80 | ( aCp & 0x3F ) ) );
    }
}

} // namespace


void throwNetloom( JNIEnv* aEnv, const char* aMessage )
{
    if( aEnv->ExceptionCheck() )
        return;

    jclass cls = aEnv->FindClass( "io/github/hitaf001/netloom/core/NetloomException" );

    if( !cls )
        return;

    jmethodID ctor = aEnv->GetMethodID( cls, "<init>", "(Ljava/lang/String;)V" );
    jstring   msg = toJString( aEnv, aMessage && *aMessage ? aMessage : "Operation failed." );

    if( ctor && msg )
    {
        jthrowable ex = static_cast<jthrowable>( aEnv->NewObject( cls, ctor, msg ) );

        if( ex )
        {
            aEnv->Throw( ex );
            aEnv->DeleteLocalRef( ex );
        }
    }
    else
    {
        aEnv->ThrowNew( cls, "Operation failed." );
    }

    if( msg )
        aEnv->DeleteLocalRef( msg );

    aEnv->DeleteLocalRef( cls );
}


jlong wrap( JNIEnv* aEnv, kp_board* aBoard, const char* aError, const char* aFallback )
{
    if( !aBoard )
    {
        throwNetloom( aEnv, aError && *aError ? aError : aFallback );
        return 0;
    }

    return handle( new BoardPtr( aBoard, kp_board_free ) );
}


jstring toJString( JNIEnv* aEnv, const char* aText )
{
    if( !aText )
    {
        static const jchar empty = 0;
        return aEnv->NewString( &empty, 0 );
    }

    return toJString( aEnv, aText, std::strlen( aText ) );
}


jstring toJString( JNIEnv* aEnv, const char* aData, size_t aLength )
{
    if( !aData || aLength == 0 )
    {
        static const jchar empty = 0;
        return aEnv->NewString( &empty, 0 );
    }

    std::vector<jchar> out;
    out.reserve( aLength );
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>( aData );
    size_t               i = 0;

    while( i < aLength )
    {
        const unsigned char c = bytes[i];

        if( c < 0x80 )
        {
            out.push_back( static_cast<jchar>( c ) );
            i += 1;
        }
        else if( ( c & 0xE0 ) == 0xC0 )
        {
            if( c >= 0xC2 && i + 1 < aLength && ( bytes[i + 1] & 0xC0 ) == 0x80 )
            {
                const uint32_t cp = ( static_cast<uint32_t>( c & 0x1F ) << 6 ) | ( bytes[i + 1] & 0x3F );
                out.push_back( static_cast<jchar>( cp ) );
                i += 2;
            }
            else
            {
                out.push_back( 0xFFFD );
                i += 1;
            }
        }
        else if( ( c & 0xF0 ) == 0xE0 )
        {
            if( i + 2 < aLength && ( bytes[i + 1] & 0xC0 ) == 0x80 && ( bytes[i + 2] & 0xC0 ) == 0x80 )
            {
                const uint32_t cp = ( static_cast<uint32_t>( c & 0x0F ) << 12 )
                                    | ( static_cast<uint32_t>( bytes[i + 1] & 0x3F ) << 6 )
                                    | ( bytes[i + 2] & 0x3F );

                if( cp >= 0x800 && ( cp < 0xD800 || cp > 0xDFFF ) )
                {
                    out.push_back( static_cast<jchar>( cp ) );
                    i += 3;
                }
                else
                {
                    out.push_back( 0xFFFD );
                    i += 1;
                }
            }
            else
            {
                out.push_back( 0xFFFD );
                i += 1;
            }
        }
        else if( ( c & 0xF8 ) == 0xF0 )
        {
            if( i + 3 < aLength && ( bytes[i + 1] & 0xC0 ) == 0x80 && ( bytes[i + 2] & 0xC0 ) == 0x80
                && ( bytes[i + 3] & 0xC0 ) == 0x80 )
            {
                const uint32_t cp = ( static_cast<uint32_t>( c & 0x07 ) << 18 )
                                    | ( static_cast<uint32_t>( bytes[i + 1] & 0x3F ) << 12 )
                                    | ( static_cast<uint32_t>( bytes[i + 2] & 0x3F ) << 6 )
                                    | ( bytes[i + 3] & 0x3F );

                if( cp >= 0x10000 && cp <= 0x10FFFF )
                {
                    const uint32_t u = cp - 0x10000;
                    out.push_back( static_cast<jchar>( 0xD800 + ( u >> 10 ) ) );
                    out.push_back( static_cast<jchar>( 0xDC00 + ( u & 0x3FF ) ) );
                    i += 4;
                }
                else
                {
                    out.push_back( 0xFFFD );
                    i += 1;
                }
            }
            else
            {
                out.push_back( 0xFFFD );
                i += 1;
            }
        }
        else
        {
            out.push_back( 0xFFFD );
            i += 1;
        }
    }

    return aEnv->NewString( out.data(), static_cast<jsize>( out.size() ) );
}


std::string fromJString( JNIEnv* aEnv, jstring aString )
{
    if( !aString )
        return {};

    const jsize len = aEnv->GetStringLength( aString );

    if( len <= 0 )
        return {};

    const jchar* chars = aEnv->GetStringChars( aString, nullptr );

    if( !chars )
        return {};

    std::string out;
    out.reserve( static_cast<size_t>( len ) );

    for( jsize i = 0; i < len; i++ )
    {
        uint32_t cp = chars[i];

        if( cp >= 0xD800 && cp <= 0xDBFF )
        {
            if( i + 1 < len && chars[i + 1] >= 0xDC00 && chars[i + 1] <= 0xDFFF )
            {
                cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( chars[++i] - 0xDC00 );
            }
            else
            {
                cp = 0xFFFD;
            }
        }
        else if( cp >= 0xDC00 && cp <= 0xDFFF )
        {
            cp = 0xFFFD;
        }

        appendUtf8( out, cp );
    }

    aEnv->ReleaseStringChars( aString, chars );
    return out;
}


jbyteArray toJByteArray( JNIEnv* aEnv, const void* aData, size_t aLength )
{
    jbyteArray out = aEnv->NewByteArray( static_cast<jsize>( aLength ) );

    if( out && aData && aLength > 0 )
        aEnv->SetByteArrayRegion( out, 0, static_cast<jsize>( aLength ), reinterpret_cast<const jbyte*>( aData ) );

    return out;
}


jintArray toJIntArray( JNIEnv* aEnv, const int32_t* aData, size_t aCount )
{
    static_assert( sizeof( jint ) == sizeof( int32_t ), "jint must match int32_t" );
    jintArray out = aEnv->NewIntArray( static_cast<jsize>( aCount ) );

    if( out && aData && aCount > 0 )
        aEnv->SetIntArrayRegion( out, 0, static_cast<jsize>( aCount ), reinterpret_cast<const jint*>( aData ) );

    return out;
}


jintArray toJIntArray( JNIEnv* aEnv, const std::vector<int32_t>& aData )
{
    return toJIntArray( aEnv, aData.data(), aData.size() );
}


jdoubleArray toJDoubleArray( JNIEnv* aEnv, const double* aData, size_t aCount )
{
    static_assert( sizeof( jdouble ) == sizeof( double ), "jdouble must match double" );
    jdoubleArray out = aEnv->NewDoubleArray( static_cast<jsize>( aCount ) );

    if( out && aData && aCount > 0 )
        aEnv->SetDoubleArrayRegion( out, 0, static_cast<jsize>( aCount ), aData );

    return out;
}


jdoubleArray toJDoubleArray( JNIEnv* aEnv, const std::vector<double>& aData )
{
    return toJDoubleArray( aEnv, aData.data(), aData.size() );
}


jfloatArray toJFloatArray( JNIEnv* aEnv, const float* aData, size_t aCount )
{
    static_assert( sizeof( jfloat ) == sizeof( float ), "jfloat must match float" );
    jfloatArray out = aEnv->NewFloatArray( static_cast<jsize>( aCount ) );

    if( out && aData && aCount > 0 )
        aEnv->SetFloatArrayRegion( out, 0, static_cast<jsize>( aCount ), aData );

    return out;
}


jfloatArray toJFloatArray( JNIEnv* aEnv, const std::vector<float>& aData )
{
    return toJFloatArray( aEnv, aData.data(), aData.size() );
}


jobjectArray toJStringArray( JNIEnv* aEnv, const std::vector<std::string>& aStrings )
{
    jclass stringClass = aEnv->FindClass( "java/lang/String" );

    if( !stringClass )
        return nullptr;

    jobjectArray out = aEnv->NewObjectArray( static_cast<jsize>( aStrings.size() ), stringClass, nullptr );
    aEnv->DeleteLocalRef( stringClass );

    if( !out )
        return nullptr;

    for( size_t i = 0; i < aStrings.size(); i++ )
    {
        jstring s = toJString( aEnv, aStrings[i].data(), aStrings[i].size() );

        if( s )
        {
            aEnv->SetObjectArrayElement( out, static_cast<jsize>( i ), s );
            aEnv->DeleteLocalRef( s );
        }
    }

    return out;
}


std::vector<uint8_t> fromJByteArrayU8( JNIEnv* aEnv, jbyteArray aArray )
{
    if( !aArray )
        return {};

    const jsize len = aEnv->GetArrayLength( aArray );

    if( len <= 0 )
        return {};

    std::vector<uint8_t> out( static_cast<size_t>( len ) );
    aEnv->GetByteArrayRegion( aArray, 0, len, reinterpret_cast<jbyte*>( out.data() ) );
    return out;
}


std::vector<int32_t> fromJIntArray( JNIEnv* aEnv, jintArray aArray )
{
    static_assert( sizeof( jint ) == sizeof( int32_t ), "jint must match int32_t" );

    if( !aArray )
        return {};

    const jsize len = aEnv->GetArrayLength( aArray );

    if( len <= 0 )
        return {};

    std::vector<int32_t> out( static_cast<size_t>( len ) );
    aEnv->GetIntArrayRegion( aArray, 0, len, reinterpret_cast<jint*>( out.data() ) );
    return out;
}


std::vector<double> fromJDoubleArray( JNIEnv* aEnv, jdoubleArray aArray )
{
    if( !aArray )
        return {};

    const jsize len = aEnv->GetArrayLength( aArray );

    if( len <= 0 )
        return {};

    std::vector<double> out( static_cast<size_t>( len ) );
    aEnv->GetDoubleArrayRegion( aArray, 0, len, out.data() );
    return out;
}


std::vector<float> fromJFloatArray( JNIEnv* aEnv, jfloatArray aArray )
{
    if( !aArray )
        return {};

    const jsize len = aEnv->GetArrayLength( aArray );

    if( len <= 0 )
        return {};

    std::vector<float> out( static_cast<size_t>( len ) );
    aEnv->GetFloatArrayRegion( aArray, 0, len, out.data() );
    return out;
}


std::vector<std::string> fromJStringArray( JNIEnv* aEnv, jobjectArray aArray )
{
    if( !aArray )
        return {};

    const jsize len = aEnv->GetArrayLength( aArray );

    if( len <= 0 )
        return {};

    std::vector<std::string> out;
    out.reserve( static_cast<size_t>( len ) );

    for( jsize i = 0; i < len; i++ )
    {
        jstring s = static_cast<jstring>( aEnv->GetObjectArrayElement( aArray, i ) );
        out.push_back( fromJString( aEnv, s ) );

        if( s )
            aEnv->DeleteLocalRef( s );
    }

    return out;
}


bool readItem( JNIEnv* aEnv, jintArray aArray, kp_item& aOut )
{
    if( !aArray || aEnv->GetArrayLength( aArray ) < 5 )
        return false;

    jint buf[5] = {};
    aEnv->GetIntArrayRegion( aArray, 0, 5, buf );
    aOut.type = buf[0];
    aOut.index = buf[1];
    aOut.footprint = buf[2];
    aOut.net = buf[3];
    aOut.layer = buf[4];
    return true;
}


std::vector<kp_item> readItems( JNIEnv* aEnv, jintArray aArray )
{
    const std::vector<int32_t> raw = fromJIntArray( aEnv, aArray );
    const size_t               count = raw.size() / 5;
    std::vector<kp_item>       out;
    out.reserve( count );

    for( size_t i = 0; i < count; i++ )
    {
        const size_t base = i * 5;
        out.push_back( { raw[base], raw[base + 1], raw[base + 2], raw[base + 3], raw[base + 4] } );
    }

    return out;
}


jintArray writeItems( JNIEnv* aEnv, const kp_item* aItems, size_t aCount )
{
    std::vector<int32_t> out;
    out.reserve( aCount * 5 );

    for( size_t i = 0; i < aCount; i++ )
    {
        out.push_back( aItems[i].type );
        out.push_back( aItems[i].index );
        out.push_back( aItems[i].footprint );
        out.push_back( aItems[i].net );
        out.push_back( aItems[i].layer );
    }

    return toJIntArray( aEnv, out );
}


int32_t argb( float aR, float aG, float aB, float aA )
{
    auto byte = []( float aValue ) -> uint32_t
    {
        const float clamped = std::clamp( aValue, 0.0f, 1.0f );
        return static_cast<uint32_t>( std::lround( clamped * 255.0f ) );
    };

    return static_cast<int32_t>( ( byte( aA ) << 24 ) | ( byte( aR ) << 16 ) | ( byte( aG ) << 8 ) | byte( aB ) );
}


ByteView::ByteView( JNIEnv* aEnv, jbyteArray aArray )
    : m_env( aEnv ), m_array( aArray )
{
    if( !m_array )
        return;

    const jsize len = m_env->GetArrayLength( m_array );

    if( len <= 0 )
    {
        m_data = "";
        m_size = 0;
        return;
    }

    m_raw = m_env->GetByteArrayElements( m_array, nullptr );

    if( m_raw )
    {
        m_data = reinterpret_cast<const char*>( m_raw );
        m_size = static_cast<size_t>( len );
    }
}


ByteView::~ByteView()
{
    if( m_env && m_array && m_raw )
        m_env->ReleaseByteArrayElements( m_array, m_raw, JNI_ABORT );
}


FileSet::FileSet( JNIEnv* aEnv, jobjectArray aNames, jobjectArray aDatas, bool aKeepEmpty )
    : m_input( kp_fab_input_new() )
{
    if( !m_input || !aNames || !aDatas )
        return;

    const jsize count = std::min( aEnv->GetArrayLength( aNames ), aEnv->GetArrayLength( aDatas ) );

    for( jsize i = 0; i < count; i++ )
    {
        jstring    jname = static_cast<jstring>( aEnv->GetObjectArrayElement( aNames, i ) );
        jbyteArray jdata = static_cast<jbyteArray>( aEnv->GetObjectArrayElement( aDatas, i ) );
        const std::string name = fromJString( aEnv, jname );

        if( jdata )
        {
            ByteView bytes( aEnv, jdata );

            if( !bytes.empty() )
                kp_fab_input_add( m_input, name.c_str(), bytes.data(), bytes.size() );
            else if( aKeepEmpty )
                kp_fab_input_add( m_input, name.c_str(), "", 0 );
        }

        if( jname )
            aEnv->DeleteLocalRef( jname );

        if( jdata )
            aEnv->DeleteLocalRef( jdata );
    }
}


FileSet::~FileSet()
{
    if( m_input )
        kp_fab_input_free( m_input );
}


int32_t FileSet::root( int32_t aRoot ) const
{
    if( aRoot >= 0 )
        return aRoot;

    const int32_t guessed = m_input ? kp_sch_guess_root( m_input ) : -1;
    return guessed >= 0 ? guessed : 0;
}

} // namespace jni
