# ctest helper: PDF output. kpcli pdfcheck reads each file back (object table, every stream) and
# prints page sizes and the box of what is drawn, which shows that a board comes out in true size.

file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

# make_pdf( <name> <input> <expected output, regex> <options...> )
function( make_pdf aName aInput aExpected )
    execute_process( COMMAND ${KPCLI} pdf ${aInput} ${OUT}/${aName}.pdf ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE log
                     ERROR_VARIABLE log )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "${aName}: kpcli pdf failed (${rc}):\n${log}" )
    endif()

    execute_process( COMMAND ${KPCLI} pdfcheck ${OUT}/${aName}.pdf RESULT_VARIABLE rc OUTPUT_VARIABLE check
                     ERROR_VARIABLE check )

    if( NOT rc EQUAL 0 OR NOT "${log}${check}" MATCHES "${aExpected}" )
        message( FATAL_ERROR "${aName}:\n${log}${check}\nexpected\n  ${aExpected}" )
    endif()
endfunction()

# the board's edge is 160.02 x 108.641 mm; without a frame it is centred on the page
set( EDGE "drawing 68.490,45.889 - 228.510,154.530" )
make_pdf( sch ${SCH} "page 1: 297.00 x 210.00 mm.* 362 texts.*page 2: .*\n2 pages" )
make_pdf( sch_one ${SCH} "\n1 pages" --sheet 1 --bw )
make_pdf( films ${PCB} "page 1: 297.00 x 210.00 mm, ${EDGE}, 2 paths.*page 2: 297.00 x 210.00 mm, ${EDGE}.*\n2 pages"
          --layers "Edge.Cuts\;B.Cu,Edge.Cuts" --bw --no-frame --holes marks )
make_pdf( larger ${PCB} "note: The board does not fit on A5 at 1.5:1: the page is A4\n.*page 1: 297.00 x 210.00 mm, drawing 28.485,21.123"
          --layers "Edge.Cuts" --no-frame --paper A5 --scale 1.5 )
make_pdf( negative ${PCB} "page 1: 210.00 x 148.00 mm" --layers "B.Cu" --no-frame --paper A5 --mirror --negative )
make_pdf( framed ${PCB} "page 1: 297.00 x 210.00 mm, drawing 10.000,10.000 - 287.000,200.000" --layers "F.Cu,F.Mask,F.SilkS,Edge.Cuts" )

# one page mirrored: the solder side's drawing changes sides, the page stays
make_pdf( sides ${PCB} "page 1: [^\n]*, drawing 22.490,14.889 - 187.510,126.030.*page 2: [^\n]*, drawing 22.490,14.889 - 187.510,126.030.*\n2 pages"
          --layers "B.Cu\;~B.Cu" --no-frame --paper A5 --negative )
make_pdf( assembly ${PCB} "page 1: 297.00 x 210.00 mm.*\n2 pages" --layers "F.Mask,F.SilkS,Edge.Cuts\;~B.Mask,B.SilkS,Edge.Cuts"
          --scale 0 )

# copper zones that were never filled (Eagle's pours) are announced
make_pdf( unfilled ${BRD} "note: Copper zones without fill: 2" --layers "B.Cu,Edge.Cuts" --bw --no-frame )

# a layer the board doesn't have
execute_process( COMMAND ${KPCLI} pdf ${PCB} ${OUT}/none.pdf --layers "In7.Cu" RESULT_VARIABLE rc ERROR_VARIABLE log )

if( rc EQUAL 0 OR NOT log MATCHES "no layer In7.Cu" )
    message( FATAL_ERROR "In7.Cu was accepted:\n${log}" )
endif()
