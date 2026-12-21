# ctest helper: run an MCP stdio session against a copy of a sample board and verify every reply.
execute_process( COMMAND ${CMAKE_COMMAND} -E copy "${IN}" "${OUT}" RESULT_VARIABLE copy_rc )

if( NOT copy_rc EQUAL 0 )
    message( FATAL_ERROR "failed to copy ${IN} to ${OUT}" )
endif()

set( MCP_ARGS mcp "${OUT}" )

if( ALLOW_SAVE )
    list( APPEND MCP_ARGS --allow-save )
endif()

execute_process( COMMAND "${KPCLI}" ${MCP_ARGS}
                 INPUT_FILE "${SESSION}"
                 OUTPUT_VARIABLE mcp_out
                 ERROR_VARIABLE mcp_err
                 RESULT_VARIABLE rc )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli mcp failed (${rc}): ${mcp_err}" )
endif()

string( REPLACE "\r\n" "\n" mcp_out "${mcp_out}" )
string( REGEX REPLACE "\n$" "" mcp_out "${mcp_out}" )
# Split output lines without CMake list-parser interference from ';' or '[' inside JSON.
string( REPLACE ";" "__KP_SEMI__" mcp_safe "${mcp_out}" )
string( REPLACE "[" "__KP_LB__" mcp_safe "${mcp_safe}" )
string( REPLACE "]" "__KP_RB__" mcp_safe "${mcp_safe}" )
string( REPLACE "\n" ";" lines "${mcp_safe}" )

list( LENGTH lines actual_count )

if( NOT actual_count EQUAL 21 )
    message( FATAL_ERROR "expected 21 reply lines, got ${actual_count}\nOutput:\n${mcp_out}" )
endif()

function( check_line idx pat )
    list( GET lines ${idx} line )
    string( REPLACE "__KP_SEMI__" ";" line "${line}" )
    string( REPLACE "__KP_LB__" "[" line "${line}" )
    string( REPLACE "__KP_RB__" "]" line "${line}" )

    if( NOT line MATCHES "${pat}" )
        message( FATAL_ERROR "reply line ${idx} did not match\n  pattern: ${pat}\n  actual:  ${line}" )
    endif()
endfunction()

# 0: tools/list before initialize -> -32000
check_line( 0 [=["id":1,"error":\{"code":-32000,"message":"Call initialize first]=] )
# 1: initialize -> Netloom serverInfo and protocolVersion
check_line( 1 [=["id":2,"result":\{"protocolVersion":"2025-06-18".*"name":"Netloom"]=] )
# (notifications/initialized produces no reply line)
# 2: ping -> {}
check_line( 2 [=[^\{"jsonrpc":"2\.0","id":3,"result":\{\}\}$]=] )
# 3: tools/list -> contains all core tools
check_line( 3 [=["id":4,"result":\{"tools":\[.*"board_info".*"add_track".*"route".*"run_drc".*"save"]=] )
# 4: board_info
get_filename_component( out_name "${OUT}" NAME )
check_line( 4 "\"id\":5,\"result\":.*${out_name}.*copper_layers.*\"isError\":false" )
# 5: list_footprints with match
check_line( 5 [=["id":6,"result":.*\\"total\\":6.*P101.*"isError":false]=] )
# 6: get_footprint C1 (initially 180 deg)
check_line( 6 [=["id":7,"result":.*\\"reference\\":\\"C1\\".*\\"angle\\":180.*\\"pads\\":\[.*"isError":false]=] )
# 7: list_nets
check_line( 7 [=["id":8,"result":.*\\"name\\":\\"VCC\\".*"isError":false]=] )
# 8: add_track in empty area, no net
check_line( 8 [=["id":9,"result":.*\\"tracks\\":1.*\\"net\\":\\"\\".*\\"errors_change\\":0.*"isError":false]=] )
# 9: run_drc
check_line( 9 [=["id":10,"result":.*\\"errors\\":4.*\\"rules\\":\\"defaults\\".*"isError":false]=] )
# 10: undo
check_line( 10 [=["id":11,"result":.*\\"undone\\":\\"Add track\\".*\\"drc\\":.*"isError":false]=] )
# 11: add_via
check_line( 11 [=["id":12,"result":.*\\"x\\":90\.25,\\"y\\":46\.75.*\\"net\\":\\"GND\\".*"isError":false]=] )
# 12: move_footprint
check_line( 12 [=["id":13,"result":.*\\"reference\\":\\"P101\\",\\"x\\":80,\\"y\\":135.*"isError":false]=] )
# 13: rotate_footprint C1 -> 90
check_line( 13 [=["id":14,"result":.*\\"reference\\":\\"C1\\",\\"angle\\":90.*"isError":false]=] )
# 14: get_footprint C1 confirms angle 90
check_line( 14 [=["id":15,"result":.*\\"reference\\":\\"C1\\".*\\"angle\\":90.*"isError":false]=] )
# 15: delete_item footprint:P101
check_line( 15 [=["id":16,"result":.*\\"deleted\\":\\"footprint:P101\\".*"isError":false]=] )
# 16: route
check_line( 16 [=["id":17,"result":.*\\"tracks\\":3,\\"vias\\":0.*"isError":false]=] )
# 17: malformed JSON -> -32700
check_line( 17 [=["id":null,"error":\{"code":-32700,"message":"Parse error"\}]=] )
# 18: unknown method with string id -> -32601
check_line( 18 [=["id":"req-bad-method","error":\{"code":-32601,"message":"Method not found"\}]=] )
# 19: unknown tool -> -32602
check_line( 19 [=["id":18,"error":\{"code":-32602,"message":"Unknown tool]=] )

# 20: save
if( ALLOW_SAVE )
    check_line( 20 [=["id":19,"result":.*\\"saved\\":true.*"isError":false]=] )
    file( READ "${OUT}" saved_text )

    if( NOT saved_text MATCHES "\\(via[ \t\r\n]+\\(at 90\\.25 46\\.75\\)" )
        message( FATAL_ERROR "saved board ${OUT} does not contain the new via at (90.25, 46.75)" )
    endif()
else()
    check_line( 20 [=["id":19,"result":.*did not allow.*"isError":true]=] )
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files "${IN}" "${OUT}" RESULT_VARIABLE same )

    if( NOT same EQUAL 0 )
        message( FATAL_ERROR "board file changed despite save being disallowed" )
    endif()
endif()
