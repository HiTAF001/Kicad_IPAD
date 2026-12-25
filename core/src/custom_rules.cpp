/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 */

#include "custom_rules.h"

#include "i18n.h"
#include "sexpr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace kp
{

// ---- helpers --------------------------------------------------------------------------------

namespace
{

bool wildcard( const char* p, const char* s, bool aNoCase )
{
    // iterative * / ? matcher with one backtrack point
    const char* star = nullptr;
    const char* resume = nullptr;

    auto same = [&]( char a, char b )
    {
        return aNoCase ? std::tolower( (unsigned char) a ) == std::tolower( (unsigned char) b ) : a == b;
    };

    while( *s )
    {
        if( *p == '*' )
        {
            star = p++;
            resume = s;
        }
        else if( *p == '?' || ( *p && same( *p, *s ) ) )
        {
            ++p;
            ++s;
        }
        else if( star )
        {
            p = star + 1;
            s = ++resume;
        }
        else
        {
            return false;
        }
    }

    while( *p == '*' )
        ++p;

    return *p == 0;
}

} // namespace


bool WildcardMatch( const std::string& aPattern, const std::string& aText )
{
    return wildcard( aPattern.c_str(), aText.c_str(), true );
}


bool DiffPairBase( const std::string& aNet, std::string& aBase, std::string& aOther, int* aPolarity )
{
    // from the end: digits and '_' may follow the polarity mark (+ - P N)
    size_t count = 0;
    char   other = 0;

    for( auto it = aNet.rbegin(); it != aNet.rend(); ++it )
    {
        const char ch = *it;
        ++count;

        if( ( ch >= '0' && ch <= '9' ) || ch == '_' )
            continue;

        if( ch == '+' )
            other = '-';
        else if( ch == '-' )
            other = '+';
        else if( ch == 'P' )
            other = 'N';
        else if( ch == 'N' )
            other = 'P';

        break;
    }

    if( !other )
        return false;

    if( aPolarity )
        *aPolarity = ( other == '-' || other == 'N' ) ? 1 : -1;

    aBase = aNet.substr( 0, aNet.size() - count );
    aOther = aBase + other + aNet.substr( aNet.size() - count + 1 );
    return true;
}


// ---- condition expressions ------------------------------------------------------------------

namespace
{

/// Thrown while reading or evaluating a condition Netloom does not handle (translated reason).
struct NotHandled : std::runtime_error
{
    using std::runtime_error::runtime_error;
};


NotHandled unreadable( const std::string& aNear )
{
    return NotHandled( TrF( "condition not understood near {0}", { "\"" + aNear + "\"" } ) );
}


struct Value
{
    bool        isString = false;
    bool        defined = true;
    double      num = 0.0;
    std::string str;

    bool truth() const { return defined && ( isString ? !str.empty() : num != 0.0 ); }
};


struct Expr
{
    enum Op
    {
        OR,
        AND,
        NOT,
        EQ,
        NE,
        STRING,
        NUMBER,
        PROPERTY,   ///< A.<name>
        CALL        ///< A.<name>( args )
    };

    Op                                 op = NUMBER;
    std::string                        text;     ///< string, property or function name
    double                             num = 0.0;
    std::vector<std::unique_ptr<Expr>> args;
};


class ExprReader
{
public:
    explicit ExprReader( const std::string& aText ) :
            m_s( aText )
    {
    }

    std::unique_ptr<Expr> Read()
    {
        auto e = orExpr();
        skip();

        if( m_i != m_s.size() )
            throw unreadable( m_s.substr( m_i, 12 ) );

        return e;
    }

private:
    void skip()
    {
        while( m_i < m_s.size() && std::isspace( (unsigned char) m_s[m_i] ) )
            ++m_i;
    }

    bool eat( const char* aTok )
    {
        skip();
        const size_t n = strlen( aTok );

        if( m_s.compare( m_i, n, aTok ) == 0 )
        {
            m_i += n;
            return true;
        }

        return false;
    }

    std::unique_ptr<Expr> binary( Expr::Op aOp, std::unique_ptr<Expr> a, std::unique_ptr<Expr> b )
    {
        auto e = std::make_unique<Expr>();
        e->op = aOp;
        e->args.push_back( std::move( a ) );
        e->args.push_back( std::move( b ) );
        return e;
    }

    std::unique_ptr<Expr> orExpr()
    {
        auto e = andExpr();

        while( eat( "||" ) )
            e = binary( Expr::OR, std::move( e ), andExpr() );

        return e;
    }

    std::unique_ptr<Expr> andExpr()
    {
        auto e = cmpExpr();

        while( eat( "&&" ) )
            e = binary( Expr::AND, std::move( e ), cmpExpr() );

        return e;
    }

    std::unique_ptr<Expr> cmpExpr()
    {
        auto e = unary();

        if( eat( "==" ) )
            return binary( Expr::EQ, std::move( e ), unary() );

        if( eat( "!=" ) )
            return binary( Expr::NE, std::move( e ), unary() );

        skip();

        if( m_i < m_s.size() && ( m_s[m_i] == '<' || m_s[m_i] == '>' ) )
            throw NotHandled( TrF( "operator {0}", { std::string( 1, m_s[m_i] ) } ) );

        return e;
    }

    std::unique_ptr<Expr> unary()
    {
        // brackets and "!" inside each other: deeper than anyone writes them
        struct DEPTH
        {
            size_t& n;
            ~DEPTH() { --n; }
        } depth{ ++m_depth };

        skip();

        if( m_depth > MAX_NESTING )
            throw unreadable( m_s.substr( m_i, 12 ) );

        if( m_i < m_s.size() && m_s[m_i] == '!' && ( m_i + 1 >= m_s.size() || m_s[m_i + 1] != '=' ) )
        {
            ++m_i;
            auto e = std::make_unique<Expr>();
            e->op = Expr::NOT;
            e->args.push_back( unary() );
            return e;
        }

        return primary();
    }

    std::unique_ptr<Expr> primary()
    {
        skip();

        if( m_i >= m_s.size() )
            throw unreadable( m_s.substr( m_s.size() > 12 ? m_s.size() - 12 : 0 ) );

        const char ch = m_s[m_i];

        if( ch == '(' )
        {
            ++m_i;
            auto e = orExpr();

            if( !eat( ")" ) )
                throw unreadable( m_s.substr( m_i, 12 ) );

            return e;
        }

        if( ch == '\'' || ch == '"' )
        {
            ++m_i;
            auto e = std::make_unique<Expr>();
            e->op = Expr::STRING;

            while( m_i < m_s.size() && m_s[m_i] != ch )
                e->text += m_s[m_i++];

            if( m_i >= m_s.size() )
                throw unreadable( std::string( 1, ch ) + e->text.substr( 0, 11 ) );

            ++m_i;
            return e;
        }

        if( std::isdigit( (unsigned char) ch ) || ch == '.' || ch == '-' )
        {
            size_t end = m_i + 1;

            while( end < m_s.size() && ( std::isalnum( (unsigned char) m_s[end] ) || m_s[end] == '.' ) )
                ++end;

            auto e = std::make_unique<Expr>();
            e->op = Expr::NUMBER;
            e->num = LimitNumber( std::atof( m_s.substr( m_i, end - m_i ).c_str() ) );

            if( std::isalpha( (unsigned char) m_s[end - 1] ) )
                throw NotHandled( Tr( "number with a unit in a condition" ) );

            m_i = end;
            return e;
        }

        std::string word = ident();

        if( word == "true" || word == "false" )
        {
            auto e = std::make_unique<Expr>();
            e->op = Expr::NUMBER;
            e->num = word == "true" ? 1.0 : 0.0;
            return e;
        }

        if( word == "B" )
            throw NotHandled( Tr( "condition on a second item (B.)" ) );

        if( word != "A" || !eat( "." ) )
            throw unreadable( word );

        auto e = std::make_unique<Expr>();
        e->text = ident();

        if( eat( "(" ) )
        {
            e->op = Expr::CALL;

            if( !eat( ")" ) )
            {
                do
                {
                    e->args.push_back( orExpr() );
                } while( eat( "," ) );

                if( !eat( ")" ) )
                    throw unreadable( m_s.substr( m_i, 12 ) );
            }
        }
        else
        {
            e->op = Expr::PROPERTY;
        }

        return e;
    }

    std::string ident()
    {
        skip();
        size_t start = m_i;

        while( m_i < m_s.size() && ( std::isalnum( (unsigned char) m_s[m_i] ) || m_s[m_i] == '_' ) )
            ++m_i;

        if( start == m_i )
            throw unreadable( m_s.substr( m_i, 12 ) );

        return m_s.substr( start, m_i - start );
    }

    const std::string& m_s;
    size_t             m_i = 0;
    size_t             m_depth = 0; ///< brackets and "!" that are open
};


/// Properties and functions of one item that a condition may use.
void checkSupported( const Expr& e )
{
    if( e.op == Expr::PROPERTY )
    {
        static const char* props[] = { "NetClass", "NetName", "Type", "Layer" };

        if( std::none_of( std::begin( props ), std::end( props ), [&]( const char* p ) { return e.text == p; } ) )
            throw NotHandled( TrF( "property {0}", { "A." + e.text } ) );
    }
    else if( e.op == Expr::CALL )
    {
        if( e.text == "inDiffPair" )
        {
            if( e.args.size() != 1 || e.args[0]->op != Expr::STRING )
                throw NotHandled( TrF( "function {0}", { "A.inDiffPair()" } ) );
        }
        else if( e.text == "hasNetclass" )
        {
            if( e.args.size() != 1 || e.args[0]->op != Expr::STRING )
                throw NotHandled( TrF( "function {0}", { "A.hasNetclass()" } ) );
        }
        else if( e.text != "isPlated" || !e.args.empty() )
        {
            throw NotHandled( TrF( "function {0}", { "A." + e.text + "()" } ) );
        }
    }

    for( const auto& a : e.args )
        checkSupported( *a );
}


Value eval( const Expr& e, const RuleSubject& s )
{
    Value v;

    switch( e.op )
    {
    case Expr::OR:
        v.num = eval( *e.args[0], s ).truth() || eval( *e.args[1], s ).truth();
        return v;

    case Expr::AND:
        v.num = eval( *e.args[0], s ).truth() && eval( *e.args[1], s ).truth();
        return v;

    case Expr::NOT:
        v.num = !eval( *e.args[0], s ).truth();
        return v;

    case Expr::EQ:
    case Expr::NE:
    {
        const Value a = eval( *e.args[0], s );
        const Value b = eval( *e.args[1], s );
        bool        same = false;

        if( !a.defined || !b.defined )
            same = false;
        else if( a.isString && b.isString )
            same = WildcardMatch( b.str, a.str ) || ( e.args[0]->op == Expr::STRING && WildcardMatch( a.str, b.str ) );
        else if( !a.isString && !b.isString )
            same = a.num == b.num;

        // KiCad: an undefined side makes == false and != true
        v.num = e.op == Expr::EQ ? same : !same;
        return v;
    }

    case Expr::STRING:
        v.isString = true;
        v.str = e.text;
        return v;

    case Expr::NUMBER:
        v.num = e.num;
        return v;

    case Expr::PROPERTY:
        v.isString = true;

        if( e.text == "NetClass" )
            v.str = s.netClass;
        else if( e.text == "NetName" )
            v.str = s.netName;
        else if( e.text == "Type" )
            v.str = s.type;
        else if( e.text == "Layer" )
        {
            if( s.layer.empty() || !strcmp( s.type, "Via" ) )
                throw NotHandled( "A.Layer of an item on several layers" );

            v.str = s.layerProperty.empty() ? s.layer : s.layerProperty;
        }

        return v;

    case Expr::CALL:
        if( e.text == "isPlated" )
        {
            v.num = s.plated;
            return v;
        }

        if( e.text == "hasNetclass" )
        {
            const std::string& wanted = e.args[0]->text;
            v.num = s.classes && std::any_of( s.classes->begin(), s.classes->end(),
                                              [&]( const std::string& c ) { return WildcardMatch( wanted, c ); } );
            return v;
        }

        // inDiffPair: the net has a pair suffix and the other net is on the board
        {
            std::string base, other;

            if( s.netName.empty() || !DiffPairBase( s.netName, base, other ) || !s.boardNets
                || !s.boardNets->count( other ) )
            {
                return v;
            }

            const char* pattern = e.args[0]->text.c_str();
            bool        match = wildcard( pattern, base.c_str(), false );

            if( !match && !base.empty() && base.back() == '_' )
                match = wildcard( pattern, base.substr( 0, base.size() - 1 ).c_str(), false );

            v.num = match;
        }

        return v;
    }

    return v;
}


/// "0.2mm", "8mil", "0.2" (mm), "1in", "25um".
bool parseLength( std::string_view aText, double& aMm )
{
    std::string t( aText );
    size_t      end = 0;

    while( end < t.size() && ( std::isdigit( (unsigned char) t[end] ) || t[end] == '.' || t[end] == '-' || t[end] == '+'
                               || t[end] == 'e' || t[end] == 'E' ) )
    {
        // an 'e' only as an exponent: "1e-3", not the start of a unit
        if( ( t[end] == 'e' || t[end] == 'E' ) && ( end + 1 >= t.size() || !( std::isdigit( (unsigned char) t[end + 1] )
                                                                             || t[end + 1] == '-' ) ) )
            break;

        ++end;
    }

    if( end == 0 )
        return false;

    const double      v = LimitNumber( std::atof( t.substr( 0, end ).c_str() ), MAX_LENGTH );
    const std::string unit = t.substr( end );

    if( unit.empty() || unit == "mm" )
        aMm = v;
    else if( unit == "mil" || unit == "mils" || unit == "thou" )
        aMm = v * 0.0254;
    else if( unit == "in" || unit == "\"" )
        aMm = v * 25.4;
    else if( unit == "um" )
        aMm = v / 1000.0;
    else
        return false;

    return true;
}

} // namespace


// ---- rules ----------------------------------------------------------------------------------

struct CustomRules::Impl
{
    struct Constraint
    {
        RuleConstraint type = RuleConstraint::OTHER;
        RuleLimits     limits;
        bool           inPairs = false;
    };

    struct Rule
    {
        std::string             name;
        enum class Layers { ANY, OUTER, INNER, NAMED } layers = Layers::ANY;
        std::string             layerName;
        std::unique_ptr<Expr>   condition;   ///< null = always
        std::vector<Constraint> constraints;
        int                     severity = -1;
    };

    std::vector<Rule>        rules;
    std::vector<std::string> unsupported;
    std::string              none;
};


CustomRules::CustomRules() :
        m( std::make_unique<Impl>() )
{
}


CustomRules::~CustomRules() = default;
CustomRules::CustomRules( CustomRules&& ) noexcept = default;
CustomRules& CustomRules::operator=( CustomRules&& ) noexcept = default;


bool CustomRules::Parse( const std::string& aText, std::string& aError )
{
    m->rules.clear();
    m->unsupported.clear();

    SPool pool;
    N     root;

    try
    {
        // a .kicad_dru is a list of top-level expressions: read it as one list
        const std::string wrapped = "(dru\n" + aText + "\n)";
        SReader           r( wrapped.data(), wrapped.size() );
        root = r.ParseAll( pool );

        for( N item = root.arg( 0 ); item; item = item.next() )
        {
            if( !item.isList() || item.head() != "rule" )
                continue;

            Impl::Rule rule;
            rule.name = std::string( item.str( 0 ) );
            bool skip = false;

            for( N c = item.arg( 1 ); c && !skip; c = c.next() )
            {
                if( !c.isList() )
                    continue;

                const std::string_view key = c.head();

                if( key == "layer" )
                {
                    const std::string l( c.str( 0 ) );

                    if( l == "outer" )
                        rule.layers = Impl::Rule::Layers::OUTER;
                    else if( l == "inner" )
                        rule.layers = Impl::Rule::Layers::INNER;
                    else
                        rule.layers = Impl::Rule::Layers::NAMED, rule.layerName = l;
                }
                else if( key == "condition" )
                {
                    try
                    {
                        rule.condition = ExprReader( std::string( c.str( 0 ) ) ).Read();
                        checkSupported( *rule.condition );
                    }
                    catch( const NotHandled& e )
                    {
                        m->unsupported.push_back( rule.name + ": " + e.what() );
                        skip = true;
                    }
                }
                else if( key == "severity" )
                {
                    const std::string_view s = c.arg( 0 ).text();
                    rule.severity = s == "error" ? 0 : s == "warning" ? 1 : ( s == "ignore" || s == "exclusion" ) ? 2 : -1;
                }
                else if( key == "constraint" )
                {
                    const std::string_view type = c.arg( 0 ).text();
                    Impl::Constraint       k;

                    if( type == "track_width" )
                        k.type = RuleConstraint::TRACK_WIDTH;
                    else if( type == "via_diameter" )
                        k.type = RuleConstraint::VIA_DIAMETER;
                    else if( type == "hole_size" )
                        k.type = RuleConstraint::HOLE_SIZE;
                    else if( type == "diff_pair_gap" )
                        k.type = RuleConstraint::DIFF_PAIR_GAP;
                    else if( type == "diff_pair_uncoupled" )
                        k.type = RuleConstraint::DIFF_PAIR_UNCOUPLED;
                    else if( type == "length" )
                        k.type = RuleConstraint::LENGTH;
                    else if( type == "skew" )
                        k.type = RuleConstraint::SKEW;
                    else if( type == "via_count" )
                        k.type = RuleConstraint::VIA_COUNT;
                    else
                    {
                        m->unsupported.push_back( rule.name + ": " + TrF( "constraint {0}", { std::string( type ) } ) );
                        continue;
                    }

                    bool readable = true;

                    for( N v = c.arg( 1 ); v; v = v.next() )
                    {
                        if( v.isList() ? v.head() == "within_diff_pairs" : v.text() == "within_diff_pairs" )
                        {
                            k.inPairs = true;
                            continue;
                        }

                        if( !v.isList() )
                            continue;

                        double mm = 0.0;

                        if( !parseLength( v.arg( 0 ).text(), mm ) )
                        {
                            readable = false;
                            continue;
                        }

                        if( v.head() == "min" )
                            k.limits.min = mm;
                        else if( v.head() == "max" )
                            k.limits.max = mm;
                        else if( v.head() == "opt" )
                            k.limits.opt = mm;
                    }

                    if( !readable )
                        m->unsupported.push_back( rule.name + ": " + TrF( "a value of {0}", { std::string( type ) } ) );

                    rule.constraints.push_back( k );
                }
            }

            if( !skip && !rule.constraints.empty() )
                m->rules.push_back( std::move( rule ) );
        }
    }
    catch( const std::exception& e )
    {
        aError = e.what();
        m->rules.clear();
        return false;
    }

    return true;
}


bool CustomRules::Empty() const
{
    return m->rules.empty();
}


int CustomRules::RuleCount() const
{
    return (int) m->rules.size();
}


int CustomRules::Find( RuleConstraint aType, const RuleSubject& aSubject, RuleLimits& aLimits,
                       const RuleSubject* aOther ) const
{
    int winner = -1;
    aLimits = RuleLimits();

    for( int i = (int) m->rules.size() - 1; i >= 0 && ( aLimits.min < 0 || aLimits.max < 0 || aLimits.opt < 0 ); --i )
    {
        const Impl::Rule& r = m->rules[(size_t) i];
        auto              k = std::find_if( r.constraints.begin(), r.constraints.end(),
                                            [&]( const Impl::Constraint& c ) { return c.type == aType; } );

        if( k == r.constraints.end() )
            continue;

        // (layer ...): the item's layer, or any of them for vias and pads
        auto onLayer = [&]( const std::string& l )
        {
            switch( r.layers )
            {
            case Impl::Rule::Layers::ANY: return true;
            case Impl::Rule::Layers::OUTER: return l == "F.Cu" || l == "B.Cu";
            case Impl::Rule::Layers::INNER: return l != "F.Cu" && l != "B.Cu" && l.size() > 3
                                                   && l.compare( l.size() - 3, 3, ".Cu" ) == 0;
            case Impl::Rule::Layers::NAMED: return l == r.layerName;
            }

            return false;
        };

        bool layerOk = r.layers == Impl::Rule::Layers::ANY;

        if( !layerOk && !aSubject.layer.empty() )
            layerOk = onLayer( aSubject.layer );

        for( const std::string& l : aSubject.layers )
            layerOk = layerOk || onLayer( l );

        if( !layerOk )
            continue;

        // KiCad tries a two-item condition both ways round
        auto holds = [&]( const RuleSubject& aItem )
        {
            try
            {
                return !r.condition || eval( *r.condition, aItem ).truth();
            }
            catch( const NotHandled& )
            {
                return false;   // e.g. A.Layer of a via: not applied to this item
            }
        };

        if( !holds( aSubject ) && !( aOther && holds( *aOther ) ) )
            continue;

        if( winner < 0 )
            winner = i;

        if( aLimits.min < 0 )
            aLimits.min = k->limits.min;

        if( aLimits.max < 0 )
            aLimits.max = k->limits.max;

        if( aLimits.opt < 0 )
            aLimits.opt = k->limits.opt;
    }

    return winner;
}


bool CustomRules::OwnLimits( int aRule, RuleConstraint aType, RuleLimits& aLimits, bool* aInPairs ) const
{
    if( aRule < 0 || aRule >= (int) m->rules.size() )
        return false;

    for( const Impl::Constraint& c : m->rules[(size_t) aRule].constraints )
    {
        if( c.type != aType )
            continue;

        aLimits = c.limits;

        if( aInPairs )
            *aInPairs = c.inPairs;

        return true;
    }

    return false;
}


bool CustomRules::Has( RuleConstraint aType ) const
{
    RuleLimits lim;

    for( int i = 0; i < (int) m->rules.size(); ++i )
    {
        if( OwnLimits( i, aType, lim ) )
            return true;
    }

    return false;
}


const std::string& CustomRules::RuleName( int aRule ) const
{
    return aRule >= 0 && aRule < (int) m->rules.size() ? m->rules[(size_t) aRule].name : m->none;
}


int CustomRules::RuleSeverity( int aRule ) const
{
    return aRule >= 0 && aRule < (int) m->rules.size() ? m->rules[(size_t) aRule].severity : -1;
}


const std::vector<std::string>& CustomRules::Unsupported() const
{
    return m->unsupported;
}

} // namespace kp
