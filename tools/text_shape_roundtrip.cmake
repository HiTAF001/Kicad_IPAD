# ctest helper: board texts and graphic shapes added and edited, then undone, give the input byte for
# byte; so does setting a text and a shape back to what they were; what KiCad would not take is refused.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

set( ADD_TEXT addtext 120 90 "text=Netloom\\ntest" layer=B.SilkS w=1.2 h=1 angle=33.3 bold=1 ha=-1 )
set( ADD_RECT addshape rect 2 110 90 100 80 layer=F.SilkS width=0.12 fill=1 )
set( ADD_ARC addshape arc 3 0 0 2 1 4 0 layer=B.Fab width=0.1 )
set( ADD_EDGE addshape poly 3 10 10 40 10 40 30 layer=Edge.Cuts )

function( run NAME EXPECT )
    execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/${NAME}.kicad_pcb ${ARGN}
                     RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

    if( EXPECT STREQUAL "ok" AND ( NOT rc EQUAL 0 OR out MATCHES "FAILED" ) )
        message( FATAL_ERROR "${NAME} failed (${rc}):\n${out}\n${err}" )
    endif()

    if( EXPECT STREQUAL "refused" AND NOT out MATCHES "FAILED" )
        message( FATAL_ERROR "${NAME} was not refused:\n${out}" )
    endif()
endfunction()

function( same NAME )
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/${NAME}.kicad_pcb RESULT_VARIABLE differs )

    if( NOT differs EQUAL 0 )
        message( FATAL_ERROR "${NAME}: the file differs from the original" )
    endif()
endfunction()

run( undone ok ${ADD_TEXT} ${ADD_RECT} ${ADD_ARC} ${ADD_EDGE} settext 0 text=New angle=45 h=2 italic=1 layer=F.Fab
     setshape 0 layer=F.Cu width=0.3 undo undo undo undo undo undo )
same( undone )

run( back ok settext 0 text=New angle=45 h=2 bold=1 ha=1 settext 0 text=C1 angle=180 h=1 bold=0 ha=0
     setshape 0 layer=F.Cu width=0.3 setshape 0 layer=F.SilkS width=0.12 )
same( back )

run( added ok ${ADD_TEXT} ${ADD_RECT} ${ADD_ARC} ${ADD_EDGE} )
file( READ ${OUT}/added.kicad_pcb text )

# the way KiCad 10 writes them; the arc turned round, the rectangle from its top left corner
foreach( part "(gr_text \"Netloom\\ntest\"" "(at 120 90 33.3)" "(size 1 1.2)" "(thickness 0.2)" "(bold yes)" "(justify left mirror)"
              "(start 100 80)" "(end 110 90)" "(fill yes)" "(start 4 0)" "(mid 2 1)" "(width 0.05)" )
    string( FIND "${text}" "${part}" at )

    if( at LESS 0 )
        message( FATAL_ERROR "the added items lack ${part}" )
    endif()
endforeach()

run( empty refused addtext 1 1 text= layer=F.SilkS )
run( outline refused addtext 1 1 text=a layer=Edge.Cuts )
run( reference refused settext 0 text= )
run( unchanged refused settext 0 text=C1 )
run( thin refused addshape line 2 0 0 5 5 layer=F.SilkS width=0 )
run( point refused addshape line 2 5 5 5 5 layer=F.SilkS width=0.1 )
run( straight refused addshape arc 3 0 0 1 1 2 2 layer=F.SilkS width=0.1 )
