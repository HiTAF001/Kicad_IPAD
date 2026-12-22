# Footprint and symbol editor: parts drawn from an empty file must come out as the stored ones, and
# the check must find nothing in them.
file( MAKE_DIRECTORY ${OUT} )

set( DIP --new footprint "Test_DIP-8(1.0)_W7.62mm"
     add pad "-3.81 -3.81" 1  set 0 type thru_hole  set 0 shape rect  set 0 size.x 1.6  set 0 size.y 1.6  set 0 hole.x 0.8
     add pad "3.81 3.81" 5  set 1 shape oval  set 1 size.x 2.4  dup 1 1 4 0 -2.54
     dup 0 1 4 0 2.54  set 1-3 shape oval
     set - type through_hole  set - descr "Eight pins, 7.62 mm apart"  set - tags "DIP test"
     add rect "-5.3 -5.3 5.3 5.3" F.CrtYd
     add line "-2 -4.9 -1 -4.9" F.SilkS  add arc "-1 -4.9 0 -3.9 1 -4.9" F.SilkS  add line "1 -4.9 2 -4.9" F.SilkS
     add poly "-3.1 -4.9 -1.9 -4.9 -3.1 -3.7" F.Fab  add circle "0 0 0.5 0" F.Fab
     set reference at.y -6.3 )

# two gates and a unit for the supply
set( AMP --new symbol "Test_Amp"
     add poly "-5.08 5.08 5.08 0 -5.08 -5.08 -5.08 5.08" -
     add pin "-7.62 2.54" 3  set 0 name "+"  set 0 type input
     add pin "-7.62 -2.54" 2  set 0 name "-"  set 0 type input
     add pin "7.62 0" 1  set 0 type output
     set - unit.add 1  unit 2 1
     add pin "-7.62 2.54" 5  set 0 name "+"  set 0 type input
     add pin "-7.62 -2.54" 6  set 1 name "-"  set 1 type input
     add pin "7.62 0" 7  set 2 type output
     set - unit.add 1  unit 3 1
     add pin "-2.54 -7.62" 8  set 0 angle 270  set 0 name "V+"  set 0 type power_in
     add pin "-2.54 7.62" 4  set 0 name "V-"  set 0 type power_in
     set - field.ki_keywords "test amplifier"  set - field_add Maker  set - field.Maker "Netloom \"test\"" )

foreach( part DIP AMP )
    if( part STREQUAL "DIP" )
        set( name Test_DIP.kicad_mod )
    else()
        set( name Test_Amp.kicad_sym )
    endif()

    if( WRITE )
        set( file ${SAMPLES}/${name} )
    else()
        set( file ${OUT}/${name} )
    endif()

    execute_process( COMMAND ${KPCLI} part ${${part}} check out ${file} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

    if( rc )
        message( FATAL_ERROR "${name}: ${err}" )
    endif()

    if( out )
        message( FATAL_ERROR "${name}: the check found: ${out}" )
    endif()

    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol ${file} ${SAMPLES}/${name} RESULT_VARIABLE rc )

    if( rc )
        message( FATAL_ERROR "${name}: not the stored file; see ${file}" )
    endif()
endforeach()

message( STATUS "drawn parts ok" )
