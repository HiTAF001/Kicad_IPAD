# ctest helper for "Update PCB from Schematic": the unchanged sample needs no change; after a
# schematic edit (a net renamed by its label, a datasheet changed) the update is applied, the written board loads, and planning again against it finds
# nothing left to change. KiCad itself is checked by tools/oracle/sch_pcb_update.py.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

execute_process( COMMAND ${KPCLI} sch2pcb ${SCH} ${PCB} RESULT_VARIABLE rc OUTPUT_VARIABLE text )
string( FIND "${text}" "changes 0:" at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the unchanged sample should need no change:\n${text}" )
endif()

# the edited project: every sheet file next to the root
get_filename_component( dir ${SCH} DIRECTORY )
get_filename_component( root ${SCH} NAME )
file( GLOB sheets ${dir}/*.kicad_sch )
file( COPY ${sheets} DESTINATION ${OUT} )

file( READ ${OUT}/${root} body )
string( REPLACE "(label \"PC-DATA-IN\"" "(label \"PC-DATA-RX\"" body "${body}" )
string( REPLACE "www.st.com/resource/en/datasheet/l78.pdf" "https://example.com/l78.pdf" body "${body}" )
file( WRITE ${OUT}/${root} "${body}" )

execute_process( COMMAND ${KPCLI} sch2pcb ${OUT}/${root} ${PCB} ${OUT}/updated.kicad_pcb
                 RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err )

foreach( expect "Rename net /PC-DATA-IN to /PC-DATA-RX" "fields 1" "saved " )
    string( FIND "${text}" "${expect}" at )

    if( NOT rc EQUAL 0 OR at EQUAL -1 )
        message( FATAL_ERROR "missing \"${expect}\" (exit ${rc}):\n${text}\n${err}" )
    endif()
endforeach()

execute_process( COMMAND ${KPCLI} sch2pcb ${OUT}/${root} ${OUT}/updated.kicad_pcb RESULT_VARIABLE rc
                 OUTPUT_VARIABLE text )
string( FIND "${text}" "changes 0:" at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the updated board should be up to date:\n${text}" )
endif()

# a deleted footprint comes back from the library (samples/testlib) with its nets and fields
execute_process( COMMAND ${KPCLI} edit ${PCB} ${OUT}/noR3.kicad_pcb delete R3 RESULT_VARIABLE rc OUTPUT_VARIABLE text )
execute_process( COMMAND ${KPCLI} sch2pcb ${SCH} ${OUT}/noR3.kicad_pcb ${OUT}/withR3.kicad_pcb --fp-dir ${FPLIB}
                 RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err )

foreach( expect "Add R3 (footprint Resistor_THT:" "footprints added 1" "saved " )
    string( FIND "${text}" "${expect}" at )

    if( NOT rc EQUAL 0 OR at EQUAL -1 )
        message( FATAL_ERROR "missing \"${expect}\" (exit ${rc}):\n${text}\n${err}" )
    endif()
endforeach()

execute_process( COMMAND ${KPCLI} sch2pcb ${SCH} ${OUT}/withR3.kicad_pcb RESULT_VARIABLE rc OUTPUT_VARIABLE text )
string( FIND "${text}" "changes 0:" at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the board with the added footprint should be up to date:\n${text}" )
endif()
