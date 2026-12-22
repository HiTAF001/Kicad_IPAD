# ctest helper: flipping a selection twice (lr and tb) gives the input byte for byte, flip + undo
# gives the input byte for byte, placing a footprint on the back undoes cleanly, and flipping a
# back-placed footprint back matches a front placement (modulo fresh UUIDs).
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

set( SEL "fp:R1,fp:D1,track:0,via:0,zone:0" )
set( RECT "rect:100:70:160:115:touch" )
set( FREE_TEXT "rect:122:94:125:96:touch" )

# 1. Flip + undo = original byte for byte (lr, tb, mixed selection, rect selection, free text)
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/undone.kicad_pcb
                         flipitems ${SEL} lr flipitems ${RECT} tb flipitems ${FREE_TEXT} lr undo undo undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli flipitems + undo failed (${rc}):\n${out}\n${err}" )
endif()

execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/undone.kicad_pcb RESULT_VARIABLE same )

if( NOT same EQUAL 0 )
    message( FATAL_ERROR "file after flipitems + undo differs from the original" )
endif()

# 2. Flip twice (lr) = original byte for byte (footprints, track, via, zone)
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/twice_lr.kicad_pcb
                         flipitems ${SEL} lr flipitems ${SEL} lr
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/twice_lr.kicad_pcb RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "flipping a selection twice (lr) changed the file:\n${out}\n${err}" )
endif()

# 3. Flip twice (tb) = original byte for byte (footprints, track, via, zone)
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/twice_tb.kicad_pcb
                         flipitems ${SEL} tb flipitems ${SEL} tb
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/twice_tb.kicad_pcb RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "flipping a selection twice (tb) changed the file:\n${out}\n${err}" )
endif()

# 4. Single footprint flipped twice (lr and tb) = original byte for byte
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/fp_twice.kicad_pcb
                         flipitems fp:R1 lr flipitems fp:R1 lr flipitems fp:R1 tb flipitems fp:R1 tb
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/fp_twice.kicad_pcb RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "flipping a single footprint twice changed the file:\n${out}\n${err}" )
endif()

# 5. Place on the back + undo = new board byte for byte
execute_process( COMMAND ${KPCLI} newboard ${OUT}/new.kicad_pcb 4 RESULT_VARIABLE rc OUTPUT_VARIABLE out )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "newboard failed:\n${out}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/back_undo.kicad_pcb
                         placeback ${FP} Netloom:Test U1 20 15 45 undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/new.kicad_pcb ${OUT}/back_undo.kicad_pcb
                 RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "placeback + undo changed the board:\n${out}\n${err}" )
endif()

# 6. Place on the back, then flip lr = same as front placement (ignoring random UUIDs)
execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/front.kicad_pcb
                         place ${FP} Netloom:Test U1 20 15 45
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "place front failed:\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/back_flipped.kicad_pcb
                         place ${FP} Netloom:Test U1 20 15 45 --back flipitems fp:U1 lr
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "place --back + flipitems failed:\n${out}\n${err}" )
endif()

file( READ ${OUT}/front.kicad_pcb front_txt )
file( READ ${OUT}/back_flipped.kicad_pcb back_txt )
string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" front_norm "${front_txt}" )
string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" back_norm "${back_txt}" )

if( NOT front_norm STREQUAL back_norm )
    message( FATAL_ERROR "back-placed footprint flipped back differs from front placement" )
endif()
