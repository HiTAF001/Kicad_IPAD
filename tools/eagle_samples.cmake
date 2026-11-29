# ctest helper for the Eagle reader: the sample board and schematic load, the schematic gives
# the expected nets (checked against KiCad's import of the board by
# tools/oracle/eagle_sch_compare.py), and the KiCad files written by "kpcli convert" load with
# the same footprints and nets.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

function( netlist aFile aVar )
    execute_process( COMMAND ${KPCLI} netlist ${aFile} RESULT_VARIABLE rc OUTPUT_VARIABLE nets ERROR_VARIABLE err )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "netlist of ${aFile} failed (exit ${rc}):\n${err}" )
    endif()

    string( REPLACE "\r" "" nets "${nets}" )
    set( ${aVar} "${nets}" PARENT_SCOPE )
endfunction()

execute_process( COMMAND ${KPCLI} check ${DIR}/qwiic_button.brd ${DIR}/qwiic_button.sch
                 RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err )
string( FIND "${text}" "fp=48 " at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the Eagle samples do not load (exit ${rc}):\n${text}\n${err}" )
endif()

file( READ ${DIR}/qwiic_button.net expected )
string( REPLACE "\r" "" expected "${expected}" )
netlist( ${DIR}/qwiic_button.sch nets )

if( NOT nets STREQUAL expected )
    message( FATAL_ERROR "Eagle schematic nets differ:\n${nets}\nexpected:\n${expected}" )
endif()

foreach( f qwiic_button.brd qwiic_button.sch )
    execute_process( COMMAND ${KPCLI} convert ${DIR}/${f} ${OUT} RESULT_VARIABLE rc OUTPUT_VARIABLE text
                     ERROR_VARIABLE err )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "convert ${f} failed (exit ${rc}):\n${text}\n${err}" )
    endif()
endforeach()

execute_process( COMMAND ${KPCLI} check ${OUT}/qwiic_button.kicad_pcb RESULT_VARIABLE rc OUTPUT_VARIABLE text
                 ERROR_VARIABLE err )
string( FIND "${text}" "fp=48 " at )

if( NOT rc EQUAL 0 OR at EQUAL -1 )
    message( FATAL_ERROR "the converted board does not load the same (exit ${rc}):\n${text}\n${err}" )
endif()

netlist( ${OUT}/qwiic_button.kicad_sch nets )

if( NOT nets STREQUAL expected )
    message( FATAL_ERROR "nets of the converted schematic differ:\n${nets}\nexpected:\n${expected}" )
endif()
