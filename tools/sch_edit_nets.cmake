# ctest helper: each schematic edit either keeps the netlist of the sample hierarchy ("same") or
# changes it ("diff"). The expectations were checked against kicad-cli's netlists
# (tools/oracle/sch_edit_nets.py): drag keeps every connection, as in KiCad; move, rotate, mirror,
# delete and renaming a label do not.
set( CASES
     "same|drag R2 2.54 0"
     "same|drag R2 2.54 2.54"
     "same|drag U2A -2.54 5.08"
     "same|drag label:0 0 2.54"
     "same|drag label:3 2.54 0"
     "same|drag wire:5 2.54 0"
     "same|drag wire:20 0 -2.54"
     "same|drag junction:0 2.54 0"
     "same|sheet 1 drag #PWR036 2.54 0"
     "same|sheet 1 drag U1 0 2.54"
     "same|sheet 1 drag label:2 2.54 0"
     "same|field R3 Value 22K"
     "diff|move R2 2.54 0"
     "diff|labeltext label:0 RENAMED"
     "diff|delete C3"
     "diff|rotate R3"
     "diff|mirror R4 x" )

file( REMOVE_RECURSE ${OUT} )
get_filename_component( name ${IN} NAME )

execute_process( COMMAND ${KPCLI} netlist ${IN} RESULT_VARIABLE rc OUTPUT_VARIABLE before )

if( NOT rc EQUAL 0 OR before STREQUAL "" )
    message( FATAL_ERROR "kpcli netlist of the original failed (${rc})" )
endif()

set( n 0 )

foreach( case ${CASES} )
    string( FIND "${case}" "|" bar )
    string( SUBSTRING "${case}" 0 ${bar} expect )
    math( EXPR start "${bar} + 1" )
    string( SUBSTRING "${case}" ${start} -1 ops )
    separate_arguments( ops )
    math( EXPR n "${n} + 1" )

    execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}/${n} --all ${ops} RESULT_VARIABLE rc OUTPUT_VARIABLE log
                     ERROR_VARIABLE err )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "kpcli schedit ${ops} returned ${rc}:\n${log}${err}" )
    endif()

    execute_process( COMMAND ${KPCLI} netlist ${OUT}/${n}/${name} RESULT_VARIABLE rc OUTPUT_VARIABLE after )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "kpcli netlist after ${ops} failed (${rc})" )
    endif()

    if( expect STREQUAL "same" AND NOT before STREQUAL after )
        message( FATAL_ERROR "${ops}: the netlist changed" )
    elseif( expect STREQUAL "diff" AND before STREQUAL after )
        message( FATAL_ERROR "${ops}: the netlist did not change" )
    endif()
endforeach()
