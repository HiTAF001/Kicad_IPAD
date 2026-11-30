# ctest helper: board house presets of the fabrication outputs. JLCPCB and PCBWay get Protel Gerber
# extensions and their own BOM / placement (CPL) columns instead of the generic files, and the
# board-only zip (Gerbers + drill files) must read back as the whole board.

function( check_first_line aGlob aExpected )
    file( GLOB found ${aGlob} )
    list( LENGTH found n )

    if( NOT n EQUAL 1 )
        message( FATAL_ERROR "expected one file ${aGlob}, found: ${found}" )
    endif()

    file( STRINGS ${found} lines LIMIT_COUNT 1 )

    if( NOT "${lines}" STREQUAL "${aExpected}" )
        message( FATAL_ERROR "${found}: header\n  ${lines}\nexpected\n  ${aExpected}" )
    endif()
endfunction()

foreach( preset jlcpcb pcbway )
    set( dir ${OUT}/${preset} )
    file( REMOVE_RECURSE ${dir} )
    file( MAKE_DIRECTORY ${dir} )
    execute_process( COMMAND ${KPCLI} fab ${IN} ${dir} --preset ${preset} RESULT_VARIABLE rc OUTPUT_VARIABLE log )

    if( NOT rc EQUAL 0 )
        message( FATAL_ERROR "kpcli fab --preset ${preset} failed (${rc}):\n${log}" )
    endif()

    foreach( ext gtl gbl gto gts gm1 )
        file( GLOB found ${dir}/*.${ext} )

        if( NOT found )
            message( FATAL_ERROR "${preset}: no .${ext} Gerber" )
        endif()
    endforeach()

    file( GLOB found ${dir}/*-PTH.drl )

    if( NOT found )
        message( FATAL_ERROR "${preset}: no -PTH.drl" )
    endif()

    file( GLOB generic ${dir}/*-pos.csv ${dir}/*-bom.csv ${dir}/*.gbr )

    if( generic )
        message( FATAL_ERROR "${preset}: generic files written: ${generic}" )
    endif()

    # the board-only zip is the whole board again
    file( GLOB zip ${dir}/*-gerbers.zip )
    execute_process( COMMAND ${KPCLI} stats ${zip} RESULT_VARIABLE rc OUTPUT_VARIABLE text )

    foreach( expect "holes: 251" "copper layers: 2" "Edge.Cuts" )
        string( FIND "${text}" "${expect}" at )

        if( NOT rc EQUAL 0 OR at EQUAL -1 )
            message( FATAL_ERROR "${preset}: missing \"${expect}\" reading ${zip}:\n${text}" )
        endif()
    endforeach()
endforeach()

check_first_line( "${OUT}/jlcpcb/*-BOM-JLCPCB.csv" "Comment,Designator,Footprint,LCSC Part #" )
check_first_line( "${OUT}/jlcpcb/*-CPL-JLCPCB.csv" "Designator,Mid X,Mid Y,Rotation,Layer" )
check_first_line( "${OUT}/pcbway/*-BOM-PCBWay.csv"
                  "Line#,Quantity,Reference Designator,Part Number,Part Description,Package,Type,Manufacturers Name,Manufacturers Part Number,Distributors Part Number" )
check_first_line( "${OUT}/pcbway/*-CPL-PCBWay.csv" "Designator,Mid X,Mid Y,Layer,Rotation" )
