# ctest libpack_roundtrip: make a pack from a folder of .pretty libraries, compare every item with
# its file, search it, and check that a cut-off pack is refused instead of crashing the reader.
function( run aRegex aExpected )
    execute_process( COMMAND ${KPCLI} libpack ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

    if( NOT rc EQUAL aExpected OR NOT "${out}${err}" MATCHES "${aRegex}" )
        message( FATAL_ERROR "libpack ${ARGN}: exit ${rc}\n${out}${err}" )
    endif()
endfunction()

run( "written" 0 footprints ${LIB} ${OUT} --version test )
run( "different=0 .*: OK" 0 check ${OUT} ${LIB} )
run( "CC-BY-SA 4.0" 0 info ${OUT} )
run( "Resistor_THT:R_Axial.*matches: 1" 0 search ${OUT} axial resistor )
run( "matches: 0" 0 search ${OUT} axial nonsense )

execute_process( COMMAND ${CMAKE_COMMAND} -E echo_append "NLPACK" OUTPUT_FILE ${OUT}.short )
run( "damaged" 1 info ${OUT}.short )
