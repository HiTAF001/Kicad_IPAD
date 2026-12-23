# ctest helper: STEP output. kpcli stepcheck reads each file back: every reference, every solid closed
# (each edge used once in both directions), box and volume. tools/oracle/step_check.py compares
# with KiCad's own files.

file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

# make_step( <name> <board> <expected output, regex> <options...> )
function( make_step aName aBoard aExpected )
    execute_process( COMMAND ${KPCLI} step ${aBoard} ${OUT}/${aName}.step ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE log
                     ERROR_VARIABLE log )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "${aName}: kpcli step failed (${rc}):\n${log}" )
    endif()

    execute_process( COMMAND ${KPCLI} stepcheck ${OUT}/${aName}.step RESULT_VARIABLE rc OUTPUT_VARIABLE check
                     ERROR_VARIABLE check )

    if( NOT rc EQUAL 0 OR NOT "${log}${check}" MATCHES "${aExpected}" )
        message( FATAL_ERROR "${aName}:\n${log}${check}\nexpected\n  ${aExpected}" )
    endif()
endfunction()

if( READER )
    set( BARE "\nbox -80.010 -49.530 0.000 - 80.010 49.530 1.600, volume 249[45]" )
    set( SHEET "\nbox [0-9.]+ -[0-9.]+ 0.000 - " )
endif()

make_step( bare ${PCB} "2 products, 1 placed, 1 solids, 0 open shells, 252 faces${BARE}" --parts none )
make_step( vias ${PCB} "1 solids, 0 open shells, 258 faces" --parts none --vias )
make_step( page ${PCB} "252 faces${SHEET}" --parts none --origin page )
# without its project: the two parts with a model there are boxes
file( COPY_FILE ${PCB} ${OUT}/alone.kicad_pcb )
make_step( parts ${OUT}/alone.kicad_pcb "guessed height: 2\n.* 57 placed, [0-9]+ solids, 0 open shells" --models ${MODELS} )
# their own models are VRML drawings, which need not be closed
make_step( project ${PCB} "products, 57 placed, [0-9]+ solids, [1-9][0-9]* open shells" --models ${MODELS} )
make_step( boxes ${PCB} " 57 placed, [0-9]+ solids, 0 open shells" --models ${MODELS} --parts boxes )
