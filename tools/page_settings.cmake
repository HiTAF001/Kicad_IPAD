# ctest helper: paper and title block of a schematic and a board, and the project's drawing sheet on their
# pages. tools/oracle/page_check.py and wks_check.py compare the same with KiCad 10.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT}/in )
file( COPY ${SAMPLES}/pic_programmer.kicad_sch ${SAMPLES}/pic_sockets.kicad_sch ${SAMPLES}/pic_programmer.kicad_pcb
      DESTINATION ${OUT}/in )
file( WRITE ${OUT}/in/pic_programmer.kicad_pro
      "{\"schematic\":{\"page_layout_descr_file\":\"frame.kicad_wks\"},\"pcbnew\":{\"page_layout_descr_file\":\"gone.kicad_wks\"},\"text_variables\":{\"ORDER\":\"A-17\"}}\n" )
file( WRITE ${OUT}/in/frame.kicad_wks
"(kicad_wks (version 20231118) (generator \"test\")
  (setup (textsize 1.5 1.5) (linewidth 0.15) (textlinewidth 0.15) (left_margin 10) (right_margin 10) (top_margin 10) (bottom_margin 10))
  (rect (start 0 0 ltcorner) (end 0 0))
  (line (start 50 20) (end 0 20))
  (tbtext \"\${TITLE}, order \${ORDER}, sheet \${#}/\${##}\" (pos 48 16)))\n" )
set( SCH ${OUT}/in/pic_programmer.kicad_sch )
set( PCB ${OUT}/in/pic_programmer.kicad_pcb )

function( run expected out )
    execute_process( COMMAND ${KPCLI} ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err )

    if( NOT rc EQUAL expected )
        message( FATAL_ERROR "kpcli ${ARGN} returned ${rc}:\n${log}${err}" )
    endif()

    set( ${out} "${log}${err}" PARENT_SCOPE )
endfunction()

function( expect path )
    file( READ ${path} text )

    foreach( want ${ARGN} )
        string( FIND "${text}" "${want}" at )

        if( at EQUAL -1 )
            message( FATAL_ERROR "${path} has no ${want}" )
        endif()
    endforeach()
endfunction()

function( same a b )
    file( READ ${a} left )
    file( READ ${b} right )

    if( NOT left STREQUAL right )
        message( FATAL_ERROR "${a} and ${b} differ" )
    endif()
endfunction()

# one sheet: the other keeps its page
run( 0 log schedit ${SCH} ${OUT}/one --all sheet 1 page one "title=Sockets\;paper=A3\;portrait=1" )
expect( ${OUT}/one/pic_sockets.kicad_sch "(title \"Sockets\")" "(paper \"A3\" portrait)" )
same( ${SCH} ${OUT}/one/pic_programmer.kicad_sch )

# every sheet, a page of one's own size, and back again
run( 0 log schedit ${SCH} ${OUT}/all --all page all "paper=User\;size=300x200.5\;rev=7\;c9=last" )
expect( ${OUT}/all/pic_programmer.kicad_sch "(paper \"User\" 300 200.5)" "(rev \"7\")" "(comment 9 \"last\")" )
expect( ${OUT}/all/pic_sockets.kicad_sch "(paper \"User\" 300 200.5)" "(rev \"7\")" "(comment 9 \"last\")" )
run( 0 log schedit ${SCH} ${OUT}/back --all page all "paper=A2\;title=\;date=\;rev=\;company=" undo )
same( ${SCH} ${OUT}/back/pic_programmer.kicad_sch )
same( ${OUT}/in/pic_sockets.kicad_sch ${OUT}/back/pic_sockets.kicad_sch )

# the board, a page too small and a paper nobody knows
run( 0 log edit ${PCB} ${OUT}/board.kicad_pcb page "paper=A3\;title=Lamp \"four\"\;company=" )
expect( ${OUT}/board.kicad_pcb "(paper \"A3\")" "(title \"Lamp \\\"four\\\"\")" )
run( 0 log edit ${PCB} ${OUT}/board_back.kicad_pcb page "paper=A3\;title=x" undo )
same( ${PCB} ${OUT}/board_back.kicad_pcb )

foreach( wrong "paper=User\;size=10x200" "paper=A9" )
    execute_process( COMMAND ${KPCLI} edit ${PCB} ${OUT}/wrong.kicad_pcb page "${wrong}" OUTPUT_VARIABLE log ERROR_QUIET )

    if( NOT log MATCHES "page [^\n]*FAILED" )
        message( FATAL_ERROR "${wrong} was not refused:\n${log}" )
    endif()
endforeach()

# the drawing sheet of the project, its variables and the number of the sheet
run( 0 log sheetframe ${OUT}/all/pic_programmer.kicad_sch )
run( 0 log sheetframe ${SCH} )

if( NOT log MATCHES "text [^\n]* right [^\n]*order A-17, sheet 1/2" AND NOT log MATCHES "text [^\n]*order A-17, sheet 1/2" )
    message( FATAL_ERROR "the text of the drawing sheet is missing:\n${log}" )
endif()

# a board whose drawing sheet is gone still gets its page
run( 0 log pdf ${PCB} ${OUT}/board.pdf --layers Edge.Cuts )
