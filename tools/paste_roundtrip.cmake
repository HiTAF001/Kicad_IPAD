# ctest helper: board clipboard copy & paste round-trips, undo byte-for-byte, standalone footprint
# paste, cross-version net table handling, and refusal of missing layers.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

set( RECT "rect:100:70:160:115:touch" )
set( OX "130" )
set( OY "92.5" )

# 1. Copy a rectangle of pic_programmer.kicad_pcb at (OX, OY)
execute_process( COMMAND ${KPCLI} copy ${IN} ${RECT} ${OX} ${OY} ${OUT}/clip1.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli copy failed (${rc}):\n${out}\n${err}" )
endif()

# 2. Paste into kpcli newboard output (2 copper layers) and check paste + undo = byte for byte
execute_process( COMMAND ${KPCLI} newboard ${OUT}/new.kicad_pcb 2
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli newboard failed (${rc}):\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/pasted_new.kicad_pcb
                         paste ${OUT}/clip1.txt ${OX} ${OY}
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli paste into newboard failed (${rc}):\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/new_undo.kicad_pcb
                         paste ${OUT}/clip1.txt ${OX} ${OY} undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/new.kicad_pcb ${OUT}/new_undo.kicad_pcb
                 RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "paste into newboard + undo changed the file:\n${out}\n${err}" )
endif()

# 3. Copying the pasted items from newboard again gives the same clipboard text apart from UUIDs
execute_process( COMMAND ${KPCLI} copy ${OUT}/pasted_new.kicad_pcb ${RECT} ${OX} ${OY} ${OUT}/clip2.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli copy of pasted items failed (${rc}):\n${out}\n${err}" )
endif()

file( READ ${OUT}/clip1.txt clip1_txt )
file( READ ${OUT}/clip2.txt clip2_txt )

if( clip1_txt STREQUAL clip2_txt )
    message( FATAL_ERROR "pasted items kept the original UUIDs instead of getting fresh ones" )
endif()

string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" clip1_norm "${clip1_txt}" )
string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" clip2_norm "${clip2_txt}" )

if( NOT clip1_norm STREQUAL clip2_norm )
    message( FATAL_ERROR "copying pasted items from newboard differs from original clipboard (modulo UUIDs)" )
endif()

# 4. Paste into the same board (pic_programmer), check first / kp_board_items_since, and paste + undo = byte for byte
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/pasted_same.kicad_pcb
                         paste ${OUT}/clip1.txt ${OX} ${OY}
                 RESULT_VARIABLE rc OUTPUT_VARIABLE paste_out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli paste into same board failed (${rc}):\n${paste_out}\n${err}" )
endif()

string( REGEX MATCH "first=([0-9]+)" _m "${paste_out}" )
set( FIRST_IDX "${CMAKE_MATCH_1}" )

if( "${FIRST_IDX}" STREQUAL "" )
    message( FATAL_ERROR "kpcli paste did not report first index:\n${paste_out}" )
endif()

execute_process( COMMAND ${KPCLI} copy ${OUT}/pasted_same.kicad_pcb "since:${FIRST_IDX}" ${OX} ${OY} ${OUT}/clip3.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli copy since:${FIRST_IDX} failed (${rc}):\n${out}\n${err}" )
endif()

file( READ ${OUT}/clip3.txt clip3_txt )
string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" clip3_norm "${clip3_txt}" )

if( NOT clip1_norm STREQUAL clip3_norm )
    message( FATAL_ERROR "copying pasted items from same board via since:${FIRST_IDX} differs (modulo UUIDs)" )
endif()

execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}/same_undo.kicad_pcb
                         paste ${OUT}/clip1.txt ${OX} ${OY} undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/same_undo.kicad_pcb
                 RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "paste into same board + undo changed the file:\n${out}\n${err}" )
endif()

# 5. Paste standalone KP_CLIP_FOOTPRINT (.kicad_mod) + undo
execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/fp_pasted.kicad_pcb
                         paste ${FP} 40 30
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli paste of standalone footprint failed (${rc}):\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/fp_undo.kicad_pcb
                         paste ${FP} 40 30 undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/new.kicad_pcb ${OUT}/fp_undo.kicad_pcb
                 RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "standalone footprint paste + undo changed the file:\n${out}\n${err}" )
endif()

# 6. Paste into a KiCad 9 board with a net table (ecc83-pp) + undo = byte for byte
execute_process( COMMAND ${KPCLI} edit ${IN9} ${OUT}/v9_pasted.kicad_pcb
                         paste ${OUT}/clip1.txt 50 50
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli paste into KiCad 9 board failed (${rc}):\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${IN9} ${OUT}/v9_undo.kicad_pcb
                         paste ${OUT}/clip1.txt 50 50 undo
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN9} ${OUT}/v9_undo.kicad_pcb
                 RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "paste into KiCad 9 board + undo changed the file:\n${out}\n${err}" )
endif()

# 7. Missing layer refusal: inner copper layer track pasted onto a 2-layer board must fail cleanly
execute_process( COMMAND ${KPCLI} newboard ${OUT}/four.kicad_pcb 4
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )
execute_process( COMMAND ${KPCLI} edit ${OUT}/four.kicad_pcb ${OUT}/four_tr.kicad_pcb
                         track 10 10 20 10 0.25 In1.Cu 0
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "creating 4-layer inner track failed:\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} copy ${OUT}/four_tr.kicad_pcb track:0 10 10 ${OUT}/inner_clip.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "copying inner track failed:\n${out}\n${err}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${OUT}/new.kicad_pcb ${OUT}/should_fail.kicad_pcb
                         paste ${OUT}/inner_clip.txt 10 10
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( rc EQUAL 0 )
    message( FATAL_ERROR "expected paste of In1.Cu track onto 2-layer board to fail, but it succeeded:\n${out}" )
endif()

if( NOT out MATCHES "In1\\.Cu" )
    message( FATAL_ERROR "missing layer error did not name In1.Cu:\n${out}\n${err}" )
endif()
