# ctest helper for Phase 9: footprints from package dimensions and a symbol from a pin list
# (samples/libgen/*.json), the symbol library and library table helpers, and two descriptions
# that must be refused. The expected pads are those of KiCad 10's own footprints for the same
# packages; tools/oracle/libgen_compare.py and symgen_check.py check against KiCad itself.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

function( run_ok )
    execute_process( COMMAND ${KPCLI} ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "kpcli ${ARGN} failed (exit ${rc}):\n${text}\n${err}" )
    endif()

    set( RUN_TEXT "${text}" PARENT_SCOPE )
endfunction()

function( expect aFile aText )
    file( READ ${aFile} content )
    string( FIND "${content}" "${aText}" at )

    if( at EQUAL -1 )
        message( FATAL_ERROR "${aFile} does not contain \"${aText}\"" )
    endif()
endfunction()

function( expect_pads aFile aCount )
    run_ok( stats ${aFile} )
    string( FIND "${RUN_TEXT}" "pads: ${aCount} " at )

    if( at EQUAL -1 )
        message( FATAL_ERROR "${aFile} does not load with ${aCount} pads:\n${RUN_TEXT}" )
    endif()
endfunction()

# footprints: name, a pad as KiCad's library has it, and the file loads back
run_ok( fpgen ${SPECS}/soic8.json ${OUT}/soic8.kicad_mod )
expect( ${OUT}/soic8.kicad_mod "(footprint \"SOIC-8_3.9x4.9mm_P1.27mm\"" )
expect( ${OUT}/soic8.kicad_mod "(pad \"1\" smd roundrect\n\t\t(at -2.475 -1.905)\n\t\t(size 1.95 0.6)" )
expect_pads( ${OUT}/soic8.kicad_mod 8 )

run_ok( fpgen ${SPECS}/qfn16.json ${OUT}/qfn16.kicad_mod )
expect( ${OUT}/qfn16.kicad_mod "(footprint \"QFN-16-1EP_3x3mm_P0.5mm_EP1.7x1.7mm\"" )
expect( ${OUT}/qfn16.kicad_mod "(pad \"17\" smd rect\n\t\t(at 0 0)\n\t\t(size 1.7 1.7)" )
expect( ${OUT}/qfn16.kicad_mod "(pad \"\" smd roundrect\n\t\t(at -0.425 -0.425)\n\t\t(size 0.69 0.69)" )
expect_pads( ${OUT}/qfn16.kicad_mod 21 )

run_ok( fpgen ${SPECS}/sot23-5.json ${OUT}/sot23-5.kicad_mod )
expect( ${OUT}/sot23-5.kicad_mod "(footprint \"SOT-23-5\"" )
expect_pads( ${OUT}/sot23-5.kicad_mod 5 )

run_ok( fpgen ${SPECS}/tqfp32.json ${OUT}/tqfp32.kicad_mod )
expect( ${OUT}/tqfp32.kicad_mod "(footprint \"TQFP-32_7x7mm_P0.8mm\"" )
expect_pads( ${OUT}/tqfp32.kicad_mod 32 )

run_ok( fpgen ${SPECS}/dip8.json ${OUT}/dip8.kicad_mod )
expect( ${OUT}/dip8.kicad_mod "(footprint \"DIP-8_W7.62mm\"" )
expect( ${OUT}/dip8.kicad_mod "(drill 0.8)" )
expect_pads( ${OUT}/dip8.kicad_mod 8 )

# chips from the size table (the hand-soldering name carries the pad size, as KiCad's does),
# the smallest with separate paste openings; a TO-252 with the centre lead cut and a SOT-223
run_ok( fpgen ${SPECS}/r0603_hand.json ${OUT}/r0603_hand.kicad_mod )
expect( ${OUT}/r0603_hand.kicad_mod "(footprint \"R_0603_1608Metric_Pad0.98x0.95mm_HandSolder\"" )
expect( ${OUT}/r0603_hand.kicad_mod "(pad \"1\" smd roundrect\n\t\t(at -0.9125 0)\n\t\t(size 0.975 0.95)" )
expect_pads( ${OUT}/r0603_hand.kicad_mod 2 )

run_ok( fpgen ${SPECS}/c0201.json ${OUT}/c0201.kicad_mod )
expect( ${OUT}/c0201.kicad_mod "(footprint \"C_0201_0603Metric\"" )
expect( ${OUT}/c0201.kicad_mod "(pad \"2\" smd roundrect\n\t\t(at 0.32 0)\n\t\t(size 0.46 0.4)" )
expect( ${OUT}/c0201.kicad_mod "(pad \"\" smd roundrect\n\t\t(at 0.345 0)\n\t\t(size 0.318 0.36)" )
expect_pads( ${OUT}/c0201.kicad_mod 4 )

run_ok( fpgen ${SPECS}/to252.json ${OUT}/to252.kicad_mod )
expect( ${OUT}/to252.kicad_mod "(footprint \"TO-252-2\"" )
expect( ${OUT}/to252.kicad_mod "(pad \"3\" smd roundrect\n\t\t(at -5.04 2.28)\n\t\t(size 2.2 1.2)" )
expect( ${OUT}/to252.kicad_mod "(pad \"2\" smd roundrect\n\t\t(at 1.26 0)\n\t\t(size 6.4 5.8)" )
expect_pads( ${OUT}/to252.kicad_mod 7 )

run_ok( fpgen ${SPECS}/sot223.json ${OUT}/sot223.kicad_mod )
expect( ${OUT}/sot223.kicad_mod "(footprint \"SOT-223\"" )
expect( ${OUT}/sot223.kicad_mod "(pad \"4\" smd roundrect\n\t\t(at 3.0125 0)\n\t\t(size 1.975 3.2)" )
expect_pads( ${OUT}/sot223.kicad_mod 4 )

# symbol: 16 pins, loads as a schematic preview
run_ok( symgen ${SPECS}/74hc595.json ${OUT}/74hc595.kicad_sym )
expect( ${OUT}/74hc595.kicad_sym "(symbol \"74HC595\"" )
expect( ${OUT}/74hc595.kicad_sym "(name \"~{SRCLR}\"" )
expect_pads( ${OUT}/74hc595.kicad_sym 16 )

# symbol library: adding the same symbol twice keeps one, a second symbol is appended
file( READ ${SPECS}/74hc595.json spec )
string( REPLACE "\"name\":\"74HC595\"" "\"name\":\"74HC595_B\"" spec "${spec}" )
file( WRITE ${OUT}/second.json "${spec}" )
run_ok( symgen ${OUT}/second.json ${OUT}/second.kicad_sym )
run_ok( symlib -new ${OUT}/74hc595.kicad_sym ${OUT}/lib1.kicad_sym )
run_ok( symlib ${OUT}/lib1.kicad_sym ${OUT}/74hc595.kicad_sym ${OUT}/lib2.kicad_sym )
run_ok( symlib ${OUT}/lib2.kicad_sym ${OUT}/second.kicad_sym ${OUT}/lib3.kicad_sym )
file( STRINGS ${OUT}/lib2.kicad_sym two REGEX "^\t\\(symbol \"" )
file( STRINGS ${OUT}/lib3.kicad_sym three REGEX "^\t\\(symbol \"" )
list( LENGTH two n2 )
list( LENGTH three n3 )

if( NOT n2 EQUAL 1 OR NOT n3 EQUAL 2 )
    message( FATAL_ERROR "symbol library holds ${n2} / ${n3} symbols, expected 1 / 2" )
endif()

# library tables: a new row, then the same name pointing elsewhere replaces it
run_ok( libtable fp -new Netloom "\${KIPRJMOD}/Netloom.pretty" ${OUT}/fp-lib-table )
run_ok( libtable fp ${OUT}/fp-lib-table Netloom "\${KIPRJMOD}/Parts.pretty" ${OUT}/fp-lib-table2 )
expect( ${OUT}/fp-lib-table2 "(fp_lib_table" )
expect( ${OUT}/fp-lib-table2 "(lib (name \"Netloom\")(type \"KiCad\")(uri \"\${KIPRJMOD}/Parts.pretty\")" )
file( STRINGS ${OUT}/fp-lib-table2 rows REGEX "\\(lib " )
list( LENGTH rows nrows )

if( NOT nrows EQUAL 1 )
    message( FATAL_ERROR "fp-lib-table has ${nrows} rows, expected 1" )
endif()

run_ok( libtable sym -new Netloom "\${KIPRJMOD}/Netloom.kicad_sym" ${OUT}/sym-lib-table )
expect( ${OUT}/sym-lib-table "(sym_lib_table" )

# refused descriptions: a clear error, no file
foreach( bad bad_package bad_chip bad_symbol )
    if( bad STREQUAL "bad_package" )
        set( cmd fpgen )
        set( want "The body size is missing" )
    elseif( bad STREQUAL "bad_chip" )
        set( cmd fpgen )
        set( want "Unknown chip size: 0604" )
    else()
        set( cmd symgen )
        set( want "Pin number 1 is used twice" )
    endif()

    execute_process( COMMAND ${KPCLI} ${cmd} ${SPECS}/${bad}.json ${OUT}/${bad}.out RESULT_VARIABLE rc
                     OUTPUT_VARIABLE text ERROR_VARIABLE err )
    string( FIND "${text}${err}" "${want}" at )

    if( rc EQUAL 0 OR at EQUAL -1 OR EXISTS ${OUT}/${bad}.out )
        message( FATAL_ERROR "${bad}.json was not refused as expected (exit ${rc}):\n${text}\n${err}" )
    endif()
endforeach()
