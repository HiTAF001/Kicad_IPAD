/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * See vrml.h. The whole file becomes a tree of nodes first, without knowing their types; what a
 * type means is the business of the walk over the tree. Unknown nodes are thus never in the way.
 */
#include "vrml.h"
#include "../third_party/earcut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace kp
{

namespace
{

constexpr float  UNIT = 2.54f;           ///< mm, KiCad's convention
constexpr int    MAX_DEPTH = 120;        ///< nodes inside nodes
constexpr int    MAX_VISITS = 2000000;   ///< a node may be used many times, also by one that is
constexpr size_t MAX_CORNERS = 12000000; ///< of all triangles
constexpr float  MAX_SIZE = 1e6f;        ///< mm, no part is that large

struct Node;
using NodePtr = std::shared_ptr<const Node>;

/// Everything that was written behind a field's name; which member is filled depends on the type.
struct Field
{
    std::string_view     name;
    std::vector<float>   numbers;
    std::vector<NodePtr> nodes;
    std::string_view     word; ///< TRUE, FALSE, ...
};

struct Node
{
    std::string_view   type;
    std::vector<Field> fields;

    const Field* Get( std::string_view aName ) const
    {
        for( const Field& f : fields )
        {
            if( f.name == aName )
                return &f;
        }

        return nullptr;
    }

    /// The node in a field, null when there is none.
    const Node* Child( std::string_view aName ) const
    {
        const Field* f = Get( aName );
        return f && !f->nodes.empty() ? f->nodes[0].get() : nullptr;
    }

    bool Is( std::string_view aName, bool aDefault ) const
    {
        const Field* f = Get( aName );
        return f && !f->word.empty() ? f->word == "TRUE" : aDefault;
    }
};


/// Text to nodes, lengths to millimetres. Throws when the brackets do not fit or the file ends too early.
class Parser
{
public:
    explicit Parser( std::string_view aText ) : m_text( aText ) {}

    std::vector<NodePtr> Run()
    {
        Node root;

        while( peek() )
            statement( root, 0 );

        std::vector<NodePtr> out;

        for( Field& f : root.fields )
            out.insert( out.end(), f.nodes.begin(), f.nodes.end() );

        return out;
    }

private:
    [[noreturn]] static void fail() { throw std::runtime_error( "damaged VRML file" ); }

    /// The next character that is not a blank, a comma or a comment; 0 at the end.
    char peek()
    {
        while( m_at < m_text.size() )
        {
            char c = m_text[m_at];

            if( c == '#' )
            {
                while( m_at < m_text.size() && m_text[m_at] != '\n' && m_text[m_at] != '\r' )
                    ++m_at;
            }
            else if( static_cast<unsigned char>( c ) <= ' ' || c == ',' )
            {
                ++m_at;
            }
            else
            {
                return c;
            }
        }

        return 0;
    }

    std::string_view name()
    {
        peek();
        size_t from = m_at;

        while( m_at < m_text.size() && static_cast<unsigned char>( m_text[m_at] ) > ' '
               && std::string_view( ",{}[]\"#" ).find( m_text[m_at] ) == std::string_view::npos )
        {
            ++m_at;
        }

        if( m_at == from )
            fail();

        return m_text.substr( from, m_at - from );
    }

    static bool isNumber( char c ) { return ( c >= '0' && c <= '9' ) || c == '-' || c == '+' || c == '.'; }

    /// A number, whatever the computer's language is.
    float number()
    {
        std::string_view t = name();
        size_t           i = 0;
        bool             minus = t[0] == '-';
        double           v = 0;
        int              exponent = 0;

        auto digits = [&]( auto aEach )
        {
            for( ; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i )
                aEach( t[i] - '0' );
        };

        i += t[0] == '-' || t[0] == '+';

        if( i + 2 < t.size() && t[i] == '0' && ( t[i + 1] == 'x' || t[i + 1] == 'X' ) )
            return 0.0f; // only images have hexadecimal numbers

        digits( [&]( int d ) { v = v * 10 + d; } );

        if( i < t.size() && t[i] == '.' )
        {
            ++i;
            digits( [&]( int d ) { v = v * 10 + d; --exponent; } );
        }

        if( i < t.size() && ( t[i] == 'e' || t[i] == 'E' ) )
        {
            ++i;
            bool down = i < t.size() && t[i] == '-';
            int  e = 0;
            i += i < t.size() && ( t[i] == '-' || t[i] == '+' );
            digits( [&]( int d ) { e = std::min( e * 10 + d, 9999 ); } );
            exponent += down ? -e : e;
        }

        v *= std::pow( 10.0, exponent );
        return std::isfinite( v ) && std::fabs( v ) < 1e30 ? float( minus ? -v : v ) : 0.0f;
    }

    void string()
    {
        for( ++m_at; m_at < m_text.size() && m_text[m_at] != '"'; ++m_at )
            m_at += m_text[m_at] == '\\';

        if( m_at >= m_text.size() )
            fail();

        ++m_at;
    }

    /// Leaves out a pair of brackets with everything in between.
    void skipBrackets()
    {
        int depth = 0;

        do
        {
            char c = peek();

            if( !c )
                fail();

            if( c == '"' )
            {
                string();
                continue;
            }

            depth += c == '{' || c == '[';
            depth -= c == '}' || c == ']';
            ++m_at;
        } while( depth > 0 );
    }

    NodePtr node( std::string_view aType, int aDepth )
    {
        if( aDepth > MAX_DEPTH )
            fail();

        auto out = std::make_shared<Node>();
        out->type = aType;
        ++m_at; // {

        while( peek() != '}' )
            statement( *out, aDepth + 1 );

        ++m_at;
        return out;
    }

    /// DEF, USE or a node, for the field. False when the word is none of them.
    bool nodeValue( std::string_view aWord, Field& aField, int aDepth )
    {
        if( aWord == "USE" )
        {
            if( auto it = m_names.find( name() ); it != m_names.end() )
                aField.nodes.push_back( it->second );

            return true;
        }

        std::string_view defined;

        if( aWord == "DEF" )
        {
            defined = name();
            aWord = name();
        }

        if( peek() != '{' )
            return false;

        NodePtr made = node( aWord, aDepth );
        aField.nodes.push_back( made );

        if( !defined.empty() )
            m_names[defined] = std::move( made );

        return true;
    }

    /// One value, or a run of numbers.
    void value( Field& aField, int aDepth )
    {
        char c = peek();

        if( c == '"' )
        {
            string();
        }
        else if( isNumber( c ) )
        {
            for( ; isNumber( c ); c = peek() )
                aField.numbers.push_back( number() );
        }
        else
        {
            std::string_view word = name();

            if( !nodeValue( word, aField, aDepth ) )
                aField.word = word;
        }
    }

    /// A field with its value, or a node that stands alone.
    void statement( Node& aNode, int aDepth )
    {
        std::string_view word = name();
        Field            field;

        if( word == "PROTO" || word == "EXTERNPROTO" )
        {
            name();
            skipBrackets();

            if( char c = peek(); c == '{' || c == '[' )
                skipBrackets();

            return;
        }

        if( word != "DEF" && word != "USE" && peek() != '{' )
        {
            field.name = word;

            if( peek() == '[' )
            {
                ++m_at;

                while( peek() != ']' )
                    value( field, aDepth );

                ++m_at;
            }
            else
            {
                value( field, aDepth );
            }
        }
        else
        {
            nodeValue( word, field, aDepth );
        }

        convert( aNode, field, aDepth );
        aNode.fields.push_back( std::move( field ) );
    }

    /// Lengths to millimetres. A file that gives its own scale in an outermost Transform is in
    /// millimetres from there on: KiCad's rule, which goes by the order of the text.
    void convert( const Node& aNode, Field& aField, int aDepth )
    {
        bool isTransform = aNode.type == "Transform";

        if( isTransform && aDepth == 1 && aField.name == "scale"
            && std::any_of( aField.numbers.begin(), aField.numbers.end(), []( float v ) { return v != 1; } ) )
        {
            m_unit = 1;
        }
        else if( ( isTransform && ( aField.name == "translation" || aField.name == "center" ) )
                 || ( aNode.type == "Coordinate" && aField.name == "point" ) )
        {
            for( float& v : aField.numbers )
                v *= m_unit;
        }
    }

    std::string_view                              m_text;
    size_t                                        m_at = 0;
    float                                         m_unit = UNIT;
    std::unordered_map<std::string_view, NodePtr> m_names;
};


/// A number of the file as an index; far behind every list when it is none.
size_t toIndex( float aNumber )
{
    return aNumber >= 0 && aNumber < 1e9f ? size_t( aNumber ) : size_t( -1 );
}


struct Vec
{
    double x = 0, y = 0, z = 0;
};

Vec operator-( const Vec& a, const Vec& b )
{
    return { a.x - b.x, a.y - b.y, a.z - b.z };
}


/// A place in the world: three columns and an origin.
struct Place
{
    Vec x { 1, 0, 0 }, y { 0, 1, 0 }, z { 0, 0, 1 }, o;

    Vec Turn( const Vec& p ) const
    {
        return { x.x * p.x + y.x * p.y + z.x * p.z, x.y * p.x + y.y * p.y + z.y * p.z,
                 x.z * p.x + y.z * p.y + z.z * p.z };
    }

    Vec To( const Vec& p ) const
    {
        Vec t = Turn( p );
        return { t.x + o.x, t.y + o.y, t.z + o.z };
    }

    Place operator*( const Place& b ) const { return { Turn( b.x ), Turn( b.y ), Turn( b.z ), To( b.o ) }; }

    bool Mirrors() const
    {
        return x.x * ( y.y * z.z - y.z * z.y ) - x.y * ( y.x * z.z - y.z * z.x ) + x.z * ( y.x * z.y - y.y * z.x ) < 0;
    }
};


Place moved( double x, double y, double z )
{
    Place p;
    p.o = { x, y, z };
    return p;
}


/// A turn around an axis, as VRML writes it: x y z angle.
Place turned( const float* r, double aSign )
{
    double len = std::sqrt( double( r[0] ) * r[0] + double( r[1] ) * r[1] + double( r[2] ) * r[2] );
    Place  p;

    if( len <= 0 )
        return p;

    double x = r[0] / len, y = r[1] / len, z = r[2] / len;
    double c = std::cos( aSign * r[3] ), s = std::sin( aSign * r[3] ), k = 1 - c;

    p.x = { k * x * x + c, k * x * y + s * z, k * x * z - s * y };
    p.y = { k * x * y - s * z, k * y * y + c, k * y * z + s * x };
    p.z = { k * x * z + s * y, k * y * z - s * x, k * z * z + c };
    return p;
}


/// Nodes to triangles.
class Walk
{
public:
    explicit Walk( std::vector<ModelPart>& aOut ) : m_out( aOut ) {}

    void Visit( const Node& aNode, const Place& aPlace, int aDepth )
    {
        // a node that is used by nodes that are used ... costs nothing in the file
        if( ++m_visits > MAX_VISITS || m_corners > MAX_CORNERS || aDepth > MAX_DEPTH )
            throw std::runtime_error( "too large" );

        if( aNode.type == "Shape" )
        {
            if( const Node* g = aNode.Child( "geometry" ); g && g->type == "IndexedFaceSet" )
                faces( *g, material( aNode ), aPlace );
        }
        else if( aNode.type == "Transform" )
        {
            visitAll( aNode, "children", aPlace * transform( aNode ), aDepth );
        }
        else if( aNode.type == "Group" || aNode.type == "Anchor" || aNode.type == "Collision"
                 || aNode.type == "Billboard" )
        {
            visitAll( aNode, "children", aPlace, aDepth );
        }
        else if( aNode.type == "Switch" )
        {
            const Field *which = aNode.Get( "whichChoice" ), *choice = aNode.Get( "choice" );
            size_t       shown = toIndex( which && !which->numbers.empty() ? which->numbers[0] : -1 );

            if( choice && shown < choice->nodes.size() )
                Visit( *choice->nodes[shown], aPlace, aDepth + 1 );
        }
        else if( aNode.type == "LOD" )
        {
            // the first level is the finest
            if( const Node* finest = aNode.Child( "level" ) )
                Visit( *finest, aPlace, aDepth + 1 );
        }
    }

private:
    using Color = std::array<double, 4>;

    void visitAll( const Node& aNode, std::string_view aField, const Place& aPlace, int aDepth )
    {
        if( const Field* f = aNode.Get( aField ) )
        {
            for( const NodePtr& n : f->nodes )
                Visit( *n, aPlace, aDepth + 1 );
        }
    }

    static Place transform( const Node& aNode )
    {
        auto numbers = [&]( std::string_view aName, size_t aCount )
        {
            const Field* f = aNode.Get( aName );
            return f && f->numbers.size() >= aCount ? f->numbers.data() : nullptr;
        };

        const float *t = numbers( "translation", 3 ), *c = numbers( "center", 3 ), *r = numbers( "rotation", 4 );
        const float *s = numbers( "scale", 3 ), *so = numbers( "scaleOrientation", 4 );
        Place        p;

        if( t )
            p = moved( t[0], t[1], t[2] );

        if( c )
            p = p * moved( c[0], c[1], c[2] );

        if( r )
            p = p * turned( r, 1 );

        if( s )
        {
            Place scale;
            scale.x.x = s[0];
            scale.y.y = s[1];
            scale.z.z = s[2];
            p = so ? p * turned( so, 1 ) * scale * turned( so, -1 ) : p * scale;
        }

        return c ? p * moved( -c[0], -c[1], -c[2] ) : p;
    }

    /// The colour of a shape; the light of a glowing material counts as its colour.
    static Color material( const Node& aShape )
    {
        Color       out { 0.8, 0.8, 0.8, 1 };
        const Node* look = aShape.Child( "appearance" );
        const Node* m = look ? look->Child( "material" ) : nullptr;

        if( !m )
            return out;

        if( const Field* f = m->Get( "diffuseColor" ); f && f->numbers.size() >= 3 )
            std::copy_n( f->numbers.begin(), 3, out.begin() );

        if( const Field* f = m->Get( "emissiveColor" ); f && f->numbers.size() >= 3 )
        {
            for( size_t k = 0; k < 3; ++k )
                out[k] += f->numbers[k];
        }

        if( const Field* f = m->Get( "transparency" ); f && !f->numbers.empty() )
            out[3] = 1 - f->numbers[0];

        return out;
    }

    std::vector<float>& cornersOf( const Color& aColor )
    {
        uint8_t  c[4];
        uint32_t id = 0;

        for( size_t k = 0; k < 4; ++k )
        {
            c[k] = uint8_t( std::lround( std::clamp( aColor[k], 0.0, 1.0 ) * 255 ) );
            id = id << 8 | c[k];
        }

        auto [it, added] = m_parts.try_emplace( id, m_out.size() );

        if( added )
        {
            m_out.emplace_back();
            std::copy_n( c, 4, m_out.back().color );
        }

        return m_out[it->second].corners;
    }

    void faces( const Node& aSet, const Color& aColor, const Place& aPlace )
    {
        const Node*  coord = aSet.Child( "coord" );
        const Field* points = coord ? coord->Get( "point" ) : nullptr;
        const Field* index = aSet.Get( "coordIndex" );

        if( !points || !index )
            return;

        const Node*  colorNode = aSet.Child( "color" );
        const Field* colors = colorNode ? colorNode->Get( "color" ) : nullptr;
        const Field* colorIndex = aSet.Get( "colorIndex" );
        bool         perCorner = aSet.Is( "colorPerVertex", true );
        bool         turn = aSet.Is( "ccw", true ) == aPlace.Mirrors();
        size_t       count = points->numbers.size() / 3, face = 0;

        // the place of a corner in the list of indices is also that of its colour
        auto addColor = [&]( size_t aAt, size_t aPoint, Color& aSum )
        {
            size_t c = perCorner ? aPoint : face;

            if( colorIndex && !colorIndex->numbers.empty() )
            {
                size_t at = perCorner ? aAt : face;
                c = toIndex( at < colorIndex->numbers.size() ? colorIndex->numbers[at] : -1 );
            }

            if( c >= colors->numbers.size() / 3 )
                return;

            for( size_t k = 0; k < 3; ++k )
                aSum[k] += colors->numbers[c * 3 + k];

            aSum[3] += 1;
        };

        std::vector<Vec> polygon;
        Color            sum {};

        for( size_t i = 0; i <= index->numbers.size(); ++i )
        {
            float v = i < index->numbers.size() ? index->numbers[i] : -1;

            if( v >= 0 )
            {
                size_t point = toIndex( v );

                if( point >= count )
                    throw std::runtime_error( "no such point" );

                const float* p = &points->numbers[point * 3];
                polygon.push_back( aPlace.To( { p[0], p[1], p[2] } ) );

                if( colors )
                    addColor( i, point, sum );

                continue;
            }

            if( polygon.size() >= 3 )
            {
                Color own = aColor;

                for( size_t k = 0; k < 3 && sum[3] > 0; ++k )
                    own[k] = sum[k] / sum[3];

                fill( polygon, turn, cornersOf( own ) );
            }

            // an empty entry is not a face of its own
            face += !polygon.empty();
            polygon.clear();
            sum = {};
        }
    }

    void triangle( const Vec& a, const Vec& b, const Vec& c, std::vector<float>& aOut )
    {
        for( const Vec* p : { &a, &b, &c } )
        {
            for( double v : { p->x, p->y, p->z } )
            {
                if( !( std::fabs( v ) < MAX_SIZE ) )
                    throw std::runtime_error( "too large" );

                aOut.push_back( float( v ) );
            }
        }

        m_corners += 3;

        if( m_corners > MAX_CORNERS )
            throw std::runtime_error( "too large" );
    }

    /// Cuts a flat polygon, which may have dents, into triangles.
    void fill( std::vector<Vec>& aPolygon, bool aTurn, std::vector<float>& aOut )
    {
        if( aTurn )
            std::reverse( aPolygon.begin(), aPolygon.end() );

        if( aPolygon.size() == 3 )
        {
            triangle( aPolygon[0], aPolygon[1], aPolygon[2], aOut );
            return;
        }

        Vec n; // twice the area, seen along the axes

        for( size_t i = 0; i < aPolygon.size(); ++i )
        {
            Vec a = aPolygon[i] - aPolygon[0], b = aPolygon[( i + 1 ) % aPolygon.size()] - aPolygon[0];
            n.x += a.y * b.z - a.z * b.y;
            n.y += a.z * b.x - a.x * b.z;
            n.z += a.x * b.y - a.y * b.x;
        }

        double ax = std::fabs( n.x ), ay = std::fabs( n.y ), az = std::fabs( n.z );
        std::vector<std::vector<std::array<double, 2>>> ring( 1 );

        // onto the plane that shows most of it, counter-clockwise
        for( const Vec& p : aPolygon )
        {
            if( az >= ax && az >= ay )
                ring[0].push_back( { n.z < 0 ? -p.x : p.x, p.y } );
            else if( ax >= ay )
                ring[0].push_back( { n.x < 0 ? -p.y : p.y, p.z } );
            else
                ring[0].push_back( { n.y < 0 ? -p.z : p.z, p.x } );
        }

        std::vector<uint32_t> cut = mapbox::earcut<uint32_t>( ring );

        for( size_t i = 0; i + 2 < cut.size(); i += 3 )
        {
            const auto &a = ring[0][cut[i]], &b = ring[0][cut[i + 1]], &c = ring[0][cut[i + 2]];
            bool left = ( b[0] - a[0] ) * ( c[1] - a[1] ) - ( b[1] - a[1] ) * ( c[0] - a[0] ) >= 0;
            triangle( aPolygon[cut[i]], aPolygon[cut[left ? i + 1 : i + 2]], aPolygon[cut[left ? i + 2 : i + 1]], aOut );
        }
    }

    std::vector<ModelPart>&              m_out;
    std::unordered_map<uint32_t, size_t> m_parts; ///< by colour
    int                                  m_visits = 0;
    size_t                               m_corners = 0;
};

} // namespace


bool IsVrml( std::string_view aText )
{
    return aText.substr( 0, 5 ) == "#VRML";
}


bool ReadVrml( std::string_view aText, std::vector<ModelPart>& aOut )
{
    aOut.clear();

    if( aText.substr( 0, 10 ) != "#VRML V2.0" )
        return false;

    try
    {
        std::vector<NodePtr> nodes = Parser( aText ).Run();
        Walk                 walk( aOut );

        for( const NodePtr& n : nodes )
            walk.Visit( *n, Place(), 0 );
    }
    catch( const std::runtime_error& )
    {
        aOut.clear();
    }

    return !aOut.empty();
}

} // namespace kp
