# ctest helper: schematic clipboard copy & paste round-trips on samples/pic_programmer.kicad_sch
# and samples/pic_sockets.kicad_sch, paste + undo byte for byte, kp_board_items_since check,
# and copy-of-pasted parity.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

set( RECT "rect:40:40:150:150:touch" )
set( OX "95.25" )
set( OY "95.25" )
# Paste far to the right of the A4 sheet (dx = +355.6 mm = 280 * 1.27 mm, on grid)
set( PX "450.85" )
set( PY "95.25" )
set( PASTED_RECT "rect:395.6:40:505.6:150:touch" )

function( norm_clip in_text out_var )
    set( s "${in_text}" )
    string( REGEX REPLACE "\\(uuid \"[^\"]+\"\\)" "(uuid \"X\")" s "${s}" )
    string( REGEX REPLACE "\\(property \"Reference\" \"[^\"]+\"" "(property \"Reference\" \"REF\"" s "${s}" )
    string( REGEX REPLACE "\\(reference \"[^\"]+\"\\)" "(reference \"REF\")" s "${s}" )
    set( ${out_var} "${s}" PARENT_SCOPE )
endfunction()

# 1. Copy a rectangle of pic_programmer.kicad_sch root sheet at (OX, OY)
execute_process( COMMAND ${KPCLI} schcopy ${IN} 0 ${RECT} ${OX} ${OY} ${OUT}/clip1.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE copy_out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schcopy failed (${rc}):\n${copy_out}\n${err}" )
endif()

string( REGEX MATCH "copied ([0-9]+) items" _mc "${copy_out}" )
set( COPIED_ITEMS "${CMAKE_MATCH_1}" )

if( "${COPIED_ITEMS}" STREQUAL "" OR COPIED_ITEMS LESS 10 )
    message( FATAL_ERROR "unexpected copy count from schcopy:\n${copy_out}" )
endif()

file( READ ${OUT}/clip1.txt clip1_txt )
norm_clip( "${clip1_txt}" clip1_norm )

# 2a. Paste into the same sheet to the right of everything on it, check kp_board_items_since,
#     paste + undo = input byte for byte, and copying the pasted items again matches (modulo UUIDs & refs).
execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}/same --all
                         paste ${OUT}/clip1.txt ${PX} ${PY}
                         save pasted
                         undo
                         save undone
                 RESULT_VARIABLE rc OUTPUT_VARIABLE paste_out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schedit paste into same sheet failed (${rc}):\n${paste_out}\n${err}" )
endif()

string( REGEX MATCH "pasted ([0-9]+) item\\(s\\) since ([0-9]+):" _ms "${paste_out}" )
set( SINCE_COUNT "${CMAKE_MATCH_1}" )

if( NOT "${SINCE_COUNT}" STREQUAL "${COPIED_ITEMS}" )
    message( FATAL_ERROR "kp_board_items_since returned ${SINCE_COUNT}, expected ${COPIED_ITEMS}:\n${paste_out}" )
endif()

execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/same/undone/pic_programmer.kicad_sch
                 RESULT_VARIABLE same_undo )

if( NOT same_undo EQUAL 0 )
    message( FATAL_ERROR "paste into same sheet + undo changed pic_programmer.kicad_sch" )
endif()

execute_process( COMMAND ${KPCLI} schcopy ${OUT}/same/pasted/pic_programmer.kicad_sch 0 ${PASTED_RECT}
                         ${PX} ${PY} ${OUT}/clip2.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schcopy of pasted items on same sheet failed (${rc}):\n${out}\n${err}" )
endif()

file( READ ${OUT}/clip2.txt clip2_txt )

if( clip1_txt STREQUAL clip2_txt )
    message( FATAL_ERROR "pasted items in same sheet kept original UUIDs/references" )
endif()

norm_clip( "${clip2_txt}" clip2_norm )

if( NOT clip1_norm STREQUAL clip2_norm )
    message( FATAL_ERROR "copying pasted items from same sheet differs from original clipboard (modulo UUIDs/refs)" )
endif()

# 2b. Paste into samples/pic_sockets.kicad_sch, check kp_board_items_since,
#     paste + undo = byte for byte, and copying the pasted items again matches (modulo UUIDs & refs).
execute_process( COMMAND ${KPCLI} schedit ${SUB} ${OUT}/sub --all
                         paste ${OUT}/clip1.txt ${PX} ${PY}
                         save pasted
                         undo
                         save undone
                 RESULT_VARIABLE rc OUTPUT_VARIABLE sub_out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schedit paste into pic_sockets failed (${rc}):\n${sub_out}\n${err}" )
endif()

string( REGEX MATCH "pasted ([0-9]+) item\\(s\\) since ([0-9]+):" _ms2 "${sub_out}" )
set( SUB_SINCE_COUNT "${CMAKE_MATCH_1}" )

if( NOT "${SUB_SINCE_COUNT}" STREQUAL "${COPIED_ITEMS}" )
    message( FATAL_ERROR "kp_board_items_since on pic_sockets returned ${SUB_SINCE_COUNT}, expected ${COPIED_ITEMS}:\n${sub_out}" )
endif()

execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${SUB} ${OUT}/sub/undone/pic_sockets.kicad_sch
                 RESULT_VARIABLE sub_undo )

if( NOT sub_undo EQUAL 0 )
    message( FATAL_ERROR "paste into pic_sockets + undo changed pic_sockets.kicad_sch" )
endif()

execute_process( COMMAND ${KPCLI} schcopy ${OUT}/sub/pasted/pic_sockets.kicad_sch 0 ${PASTED_RECT}
                         ${PX} ${PY} ${OUT}/clip3.txt
                 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schcopy of pasted items on pic_sockets failed (${rc}):\n${out}\n${err}" )
endif()

file( READ ${OUT}/clip3.txt clip3_txt )
norm_clip( "${clip3_txt}" clip3_norm )

if( NOT clip1_norm STREQUAL clip3_norm )
    message( FATAL_ERROR "copying pasted items from pic_sockets differs from original clipboard (modulo UUIDs/refs)" )
endif()
