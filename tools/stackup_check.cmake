# ctest helper for YH0: `kpcli stackup` on the boards in samples/calc/stackup must print what
# the .txt next to each board holds. Those outputs were checked against KiCad 10 with
# tools/oracle/stackup_compare.py (pcbnew + IPC-2581): sublayers, values the file leaves
# out, and KiCad's default stack for a board without one.
#
# cmake -DKPCLI=<kpcli> -DDIR=<samples/calc/stackup> -P stackup_check.cmake

file( GLOB boards "${DIR}/*.kicad_pcb" )
list( LENGTH boards count )

if( count EQUAL 0 )
    message( FATAL_ERROR "no boards in ${DIR}" )
endif()

foreach( board ${boards} )
    get_filename_component( name "${board}" NAME_WE )
    execute_process( COMMAND "${KPCLI}" stackup "${board}"
                     OUTPUT_VARIABLE got RESULT_VARIABLE rc )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "kpcli stackup failed on ${name}" )
    endif()

    file( READ "${DIR}/${name}.txt" want )
    string( REPLACE "\r\n" "\n" got "${got}" )
    string( REPLACE "\r\n" "\n" want "${want}" )

    if( NOT got STREQUAL want )
        message( FATAL_ERROR "${name}: stackup differs\n--- expected\n${want}--- got\n${got}" )
    endif()

    message( STATUS "${name}: ok" )
endforeach()
