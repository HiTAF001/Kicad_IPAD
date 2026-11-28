# ctest helper for Phase 8: a new board gets an outline and a library footprint at two angles;
# the result loads with the footprints and pads, and undoing every step gives the new board
# back byte for byte. KiCad itself is checked by tools/oracle/place_check.py.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

execute_process( COMMAND ${KPCLI} newboard ${OUT}/new.kicad_pcb 4 RESULT_VARIABLE rc OUTPUT_VARIABLE text )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "newboard failed:\n${text}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/placed.kicad_pcb outline 2 0 0 40 30
                         place ${FP} Netloom:Test U1 10 10 0 place ${FP} Netloom:Test U2 25 15 225
                 RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err )
string( FIND "${text}" "footprints 0 -> 2, pads 0 -> 4" at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "placing failed (exit ${rc}):\n${text}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/placed.kicad_pcb ${OUT}/check.kicad_pcb RESULT_VARIABLE rc
                 OUTPUT_VARIABLE text )
string( FIND "${text}" "footprints 2 -> 2" at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the placed board does not load back:\n${text}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/undone.kicad_pcb outline 2 0 0 40 30
                         place ${FP} Netloom:Test U1 10 10 0 undo undo RESULT_VARIABLE rc OUTPUT_VARIABLE text )
file( READ ${OUT}/new.kicad_pcb a HEX )
file( READ ${OUT}/undone.kicad_pcb b HEX )

if( NOT a STREQUAL b )
    message( FATAL_ERROR "the board after undo differs from the new board:\n${text}" )
endif()
