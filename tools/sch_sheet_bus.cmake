# ctest helper: a new sub-sheet with a hierarchical label and a bus, its pins on the box and the nets
# outside. The ops were checked against KiCad 10 (tools/oracle/sch_sheet_check.py does the same with random
# projects); here kpcli's netlist has to join the resistors, and undo has to take everything out again.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )
file( COPY ${IN} DESTINATION ${OUT}/in )
get_filename_component( name ${IN} NAME )
set( ROOT ${OUT}/in/${name} )

function( run out )
    execute_process( COMMAND ${KPCLI} ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err )

    if( NOT rc EQUAL 0 OR log MATCHES "FAILED" )
        message( FATAL_ERROR "kpcli ${ARGN} returned ${rc}:\n${log}${err}" )
    endif()

    set( ${out} "${log}" PARENT_SCOPE )
endfunction()

# the box has room for one pin: it grows for the second
set( MAKE addsheet 200.66 27.94 25.4 5.08 "Amp" -
          sheet 1 label 50.8 50.8 IN hier 180 wire 50.8 50.8 63.5 50.8 symbol ${PARTS} Part 63.5 54.61 0 1 R901
          label 50.8 60.96 "D[0..1]" hier 180 bus 50.8 60.96 76.2 60.96 unfold wire@62.23,60.96 62.23 60.96 D0,D1 1 1
          symbol ${PARTS} Part 67.31 71.12 0 1 R902
          sheet 0 sheetpins sheet:0
          wire 200.66 30.48 187.96 30.48 symbol ${PARTS} Part 187.96 26.67 0 1 R911
          bus 200.66 33.02 165.1 33.02 unfold wire@171.45,33.02 171.45 33.02 D1 1 1
          symbol ${PARTS} Part 173.99 43.18 0 1 R912 )
run( log schedit ${ROOT} ${OUT}/made --all ${MAKE} )

if( NOT EXISTS ${OUT}/made/Amp.kicad_sch OR NOT log MATCHES "sheetpins sheet:0 2/2" OR NOT log MATCHES "D1 of D0 D1" )
    message( FATAL_ERROR "the sheet or its pins are missing:\n${log}" )
endif()

run( nets netlist ${OUT}/made/${name} )

foreach( pair "R901:. R911:." "R902:. R912:." )
    if( NOT nets MATCHES "\t${pair}\n" )
        message( FATAL_ERROR "no net joins ${pair}:\n${nets}" )
    endif()
endforeach()

# every step back, then all of them again
set( BACK "" )
set( AGAIN "" )

foreach( i RANGE 1 14 )
    list( APPEND BACK undo )
    list( APPEND AGAIN redo )
endforeach()

run( log schedit ${ROOT} ${OUT}/back --all ${MAKE} ${BACK} )
file( GLOB left RELATIVE ${OUT}/back ${OUT}/back/* )
file( READ ${ROOT} before )
file( READ ${OUT}/back/${name} after )

if( NOT left STREQUAL name OR NOT before STREQUAL after )
    message( FATAL_ERROR "undo left ${left}, or another root" )
endif()

run( log schedit ${ROOT} ${OUT}/again --all ${MAKE} ${BACK} ${AGAIN} )
run( again netlist ${OUT}/again/${name} )

if( NOT nets STREQUAL again )
    message( FATAL_ERROR "redo gives other nets" )
endif()
