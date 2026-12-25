# Desktop build of the Netloom core and its test tool (the iPad app is built with Xcode, see
# project.yml). Usage:
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
#   ctest --test-dir build
cmake_minimum_required( VERSION 3.16 )
project( netloom_core CXX )

set( CMAKE_CXX_STANDARD 17 )
set( CMAKE_CXX_STANDARD_REQUIRED ON )

add_library( kpcore STATIC
    core/src/sexpr.cpp
    core/src/board_parser.cpp
    core/src/stroke_font.cpp
    core/src/stroke_glyphs.cpp
    core/src/mesh.cpp
    core/src/mesh_parts.cpp
    core/src/pick.cpp
    core/src/picture.cpp
    core/src/png_image.cpp
    core/src/jpeg_image.cpp
    core/src/image_tiles.cpp
    core/src/copper_flow.cpp
    core/src/connectivity.cpp
    core/src/document.cpp
    core/src/edit.cpp
    core/src/geom.cpp
    core/src/json.cpp
    core/src/drc.cpp
    core/src/clearance.cpp
    core/src/fab.cpp
    core/src/pdf.cpp
    core/src/route.cpp
    core/src/pair_route.cpp
    core/src/net_length.cpp
    core/src/tune.cpp
    core/src/shove.cpp
    core/src/gerber.cpp
    core/src/sch_parser.cpp
    core/src/drawing_sheet.cpp
    core/src/page_settings.cpp
    core/src/sch_mesh.cpp
    core/src/sch_connectivity.cpp
    core/src/sch_bom.cpp
    core/src/sch_erc.cpp
    core/src/sch_pick.cpp
    core/src/i18n.cpp
    core/src/kpcore.cpp
    core/src/sch_document.cpp
    core/src/sch_edit.cpp
    core/src/sym_library.cpp
    core/src/sch_to_pcb.cpp
    core/src/place.cpp
    core/src/new_project.cpp
    core/src/libpack.cpp
    core/src/archive.cpp
    core/src/model3d.cpp
    core/src/outline.cpp
    core/src/part_models.cpp
    core/src/part_body.cpp
    core/src/vrml.cpp
    core/src/mesh_files.cpp
    core/src/triangle_sink.cpp
    core/src/scene3d.cpp
    core/src/step_out.cpp
    core/src/camera3d.cpp
    core/src/xml.cpp
    core/src/eagle_util.cpp
    core/src/eagle_board.cpp
    core/src/eagle_sch.cpp
    core/src/fpgen.cpp
    core/src/symgen.cpp
    core/src/part_edit.cpp
    core/src/part_footprint.cpp
    core/src/part_symbol.cpp
    core/src/antenna.cpp
    core/src/calc_tools.cpp
    core/src/field_solver.cpp
    core/src/impedance.cpp
    core/src/impedance_rules.cpp
    core/src/length_rules.cpp
    core/src/rule_block.cpp
    core/src/materials.cpp
    core/src/custom_rules.cpp
    core/src/drc_diff_pair.cpp
    core/src/drc_length.cpp
    core/src/project_rules.cpp
    core/src/stackup.cpp
    core/src/zone_fill.cpp
    core/src/zone_fill_hatch.cpp
    core/src/copper_poly.cpp
    core/third_party/clipper2/src/clipper.engine.cpp
    core/third_party/clipper2/src/clipper.offset.cpp
)
target_include_directories( kpcore PUBLIC core/include PRIVATE core/src core/third_party/clipper2/include )

# zip archives of fabrication files are inflated with zlib (part of the iOS SDK too)
find_package( ZLIB REQUIRED )
target_link_libraries( kpcore PUBLIC ZLIB::ZLIB )

find_package( Threads REQUIRED )
target_link_libraries( kpcore PUBLIC Threads::Threads )

# STEP models (Rust)
include( core/step/step.cmake )

if( CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU" )
    target_compile_options( kpcore PRIVATE -Wall -Wextra -Wno-unused-parameter )
endif()

option( NETLOOM_SANITIZE "Build with address/undefined sanitizers" OFF )

if( NETLOOM_SANITIZE )
    target_compile_options( kpcore PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer )
    target_link_options( kpcore PUBLIC -fsanitize=address,undefined )
endif()

add_executable( kpcli tools/kpcli.cpp tools/model_pack.cpp tools/render3d.cpp )
target_include_directories( kpcli PRIVATE tools core/src core/third_party/clipper2/include ) # core/src: the pack writer (libpack.h)
target_link_libraries( kpcli PRIVATE kpcore )

# Damaged files through everything the apps do with a file (tools/fuzz.py runs it)
add_executable( kpfuzz tools/fuzz.cpp )
target_link_libraries( kpfuzz PRIVATE kpcore )

if( WIN32 )
    target_link_libraries( kpfuzz PRIVATE dbghelp )
endif()

enable_testing()
file( GLOB NETLOOM_SAMPLES ${CMAKE_SOURCE_DIR}/samples/*.kicad_pcb )
add_test( NAME load_samples COMMAND kpcli check ${NETLOOM_SAMPLES} )

# The triangles of thick lines and arcs cover exactly the shape they stand for.
add_executable( strokecheck tools/strokecheck.cpp )
target_include_directories( strokecheck PRIVATE core/src )
target_link_libraries( strokecheck PRIVATE kpcore )
add_test( NAME stroke_shapes COMMAND strokecheck )

# The apps leave out what is off the screen and round ends that nobody can see
add_test( NAME mesh_parts_view COMMAND kpcli render ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_pcb
                                       ${CMAKE_BINARY_DIR}/parts.png 400 --parts --view 130 90 150 110 )
set_tests_properties( mesh_parts_view PROPERTIES PASS_REGULAR_EXPRESSION "triangles 1?[0-9][0-9][0-9][0-9][0-9] of 25895[0-9] in" )

# The parts of the draw groups: complete, in order, inside their boxes
foreach( BOARD pic_programmer ecc83-pp )
    add_test( NAME mesh_parts_${BOARD} COMMAND kpcli partcheck ${CMAKE_SOURCE_DIR}/samples/${BOARD}.kicad_pcb )
endforeach()

# Edits, then undo of every edit, must give back the original file byte for byte.
set( NETLOOM_PIC ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_pcb )
add_test( NAME edit_undo_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC} -DOUT=${CMAKE_BINARY_DIR}/undo_roundtrip.kicad_pcb
                  -P ${CMAKE_SOURCE_DIR}/tools/edit_roundtrip.cmake )

# A project from scratch: names, files, an empty schematic and board, then the board's layers and outline.
add_test( NAME new_project COMMAND kpcli newprojecttest ${CMAKE_SOURCE_DIR}/samples/calc/parts/Test_Amp.kicad_sym
                                               ${CMAKE_SOURCE_DIR}/samples/calc/parts/Test_DIP.kicad_mod )

# A project in one file (.netloom): byte for byte there and back, damaged archives refused.
add_test( NAME project_archive COMMAND kpcli projecttest ${CMAKE_SOURCE_DIR}/samples/calc/dp )

# Work recovered from an earlier session stays unsaved until it is saved.
add_test( NAME unsaved_work
          COMMAND kpcli unsaved ${NETLOOM_PIC} ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_sch
                  ${CMAKE_SOURCE_DIR}/samples/netloom_test.kicad_mod )

# Selection edits (move, rotate, delete several items): one undo step each, byte for byte.
add_test( NAME group_edit_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC} -DOUT=${CMAKE_BINARY_DIR}/group_roundtrip.kicad_pcb
                  -P ${CMAKE_SOURCE_DIR}/tools/group_edit_roundtrip.cmake )

# Flipping selections (lr/tb) and placing footprints on the back: round-trips and undo.
add_test( NAME flip_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC}
                  -DFP=${CMAKE_SOURCE_DIR}/samples/netloom_test.kicad_mod
                  -DOUT=${CMAKE_BINARY_DIR}/flip_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/flip_roundtrip.cmake )

# Board texts and graphic shapes: add, edit, undo byte for byte, refusals.
add_test( NAME text_shape_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC}
                  -DOUT=${CMAKE_BINARY_DIR}/text_shape_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/text_shape_roundtrip.cmake )

# Board clipboard copy and paste: round-trip, undo byte for byte, net tables and missing-layer refusal.
add_test( NAME paste_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC}
                  -DIN9=${CMAKE_SOURCE_DIR}/samples/ecc83-pp.kicad_pcb
                  -DFP=${CMAKE_SOURCE_DIR}/samples/netloom_test.kicad_mod
                  -DOUT=${CMAKE_BINARY_DIR}/paste_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/paste_roundtrip.cmake )

# Schematic edits on the sample hierarchy: undo gives back the files byte for byte, redo the edits.
set( NETLOOM_PIC_SCH ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_sch )
add_test( NAME sch_edit_undo_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC_SCH} -DOUT=${CMAKE_BINARY_DIR}/sch_undo_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_edit_roundtrip.cmake )

# Several schematic items turned / mirrored together: back to the input, one undo step each.
add_test( NAME sch_group_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC_SCH} -DOUT=${CMAKE_BINARY_DIR}/sch_group_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_group_roundtrip.cmake )

# Schematic clipboard copy and paste: same sheet and sub-sheet round-trips, undo byte for byte.
add_test( NAME sch_paste_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC_SCH}
                  -DSUB=${CMAKE_SOURCE_DIR}/samples/pic_sockets.kicad_sch
                  -DOUT=${CMAKE_BINARY_DIR}/sch_paste_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_paste_roundtrip.cmake )

# Schematic edits keep the netlist (drag) or change it (move, rotate, delete, ...), as in KiCad.
add_test( NAME sch_edit_nets
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC_SCH} -DOUT=${CMAKE_BINARY_DIR}/sch_edit_nets
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_edit_nets.cmake )

# A new sub-sheet, its pins and a bus through them.
add_test( NAME sch_sheet_bus
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${CMAKE_SOURCE_DIR}/samples/calc/sym/kicad8.kicad_sch
                  -DPARTS=${CMAKE_SOURCE_DIR}/samples/calc/sym/Parts.kicad_sym -DOUT=${CMAKE_BINARY_DIR}/sch_sheet_bus
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_sheet_bus.cmake )

# Page settings of sheets and boards, and the drawing sheet and variables of the project.
add_test( NAME page_settings
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DSAMPLES=${CMAKE_SOURCE_DIR}/samples -DOUT=${CMAKE_BINARY_DIR}/page_settings
                  -P ${CMAKE_SOURCE_DIR}/tools/page_settings.cmake )

# Library symbols: KiCad's layout, derived symbols, and placing them on sheets of KiCad 8 to 10. The
# expected files were checked against KiCad 10 (tools/oracle/sch_add_symbol.py).
set( NETLOOM_SYM ${CMAKE_SOURCE_DIR}/samples/calc/sym )
set( NETLOOM_PARTS ${NETLOOM_SYM}/Parts.kicad_sym )
add_test( NAME sym_library_layout COMMAND kpcli symbols ${NETLOOM_PARTS} --layout )

# KiCad's symbol repository keeps each library as a .kicad_symdir folder, one file per symbol:
# joined as KiCad joins them they must give the same symbols as the one-file libraries
add_test( NAME sym_symdir_layout COMMAND kpcli symbols ${NETLOOM_SYM}/symdir/Parts.kicad_symdir --layout )
add_test( NAME sym_symdir_pack COMMAND kpcli libpack symbols ${NETLOOM_SYM}/symdir ${CMAKE_BINARY_DIR}/symdir.nlpack )
add_test( NAME sym_symdir_check COMMAND kpcli libpack checksymbols ${CMAKE_BINARY_DIR}/symdir.nlpack ${NETLOOM_SYM} )
set_tests_properties( sym_symdir_pack PROPERTIES FIXTURES_SETUP symdir_pack )
set_tests_properties( sym_symdir_check PROPERTIES FIXTURES_REQUIRED symdir_pack )

foreach( version 8 9 10 )
    add_test( NAME sch_add_symbol_kicad${version}
              COMMAND ${CMAKE_COMMAND}
                      -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_SYM}/kicad${version}.kicad_sch
                      -DOUT=${CMAKE_BINARY_DIR}/sch_add_symbol/${version}
                      -DEXPECT=${NETLOOM_SYM}/placed/kicad${version}.kicad_sch
                      "-DOPS=wire 50.8 50.8 101.6 50.8 symbol ${NETLOOM_PARTS} Part 63.5 50.8 90 symbol ${NETLOOM_PARTS} Part_100R 88.9 54.61 symbol ${NETLOOM_PARTS} Dual 127 50.8 0 2 symbol ${NETLOOM_PARTS} Dual 127 76.2 180 1 U1 symbol ${NETLOOM_PARTS} Supply 50.8 50.8 270"
                      -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )
endforeach()

# KiCad 7's "Sim.Enable" field: "0" excludes the placed symbol from simulation, the field is dropped
add_test( NAME sch_add_symbol_sim
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_SYM}/kicad10.kicad_sch
                  -DOUT=${CMAKE_BINARY_DIR}/sch_add_symbol/sim
                  -DEXPECT=${NETLOOM_SYM}/placed/sim/kicad10.kicad_sch
                  "-DOPS=symbol ${NETLOOM_SYM}/Sim.kicad_sym Off 63.5 50.8 symbol ${NETLOOM_SYM}/Sim.kicad_sym On 101.6 50.8 90"
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )

# a sheet that is used twice: a reference of its own for each place
add_test( NAME sch_add_symbol_twice
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_SYM}/twice/twice.kicad_sch
                  -DOUT=${CMAKE_BINARY_DIR}/sch_add_symbol/twice
                  -DEXPECT=${NETLOOM_SYM}/placed/twice/twice_sub.kicad_sch
                  "-DOPS=sheet 2 symbol ${NETLOOM_PARTS} Part 50.8 50.8 symbol ${NETLOOM_PARTS} Part 63.5 50.8 0 1 R3 symbol ${NETLOOM_PARTS} Part 76.2 50.8"
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )

# KiCad keeps value and footprint the same in all units of a part: setting them on one unit
# changes the others (checked with KiCad's netlist: U1 gets the value and the footprint)
add_test( NAME sch_field_units
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_SYM}/kicad10.kicad_sch
                  -DOUT=${CMAKE_BINARY_DIR}/sch_field_units
                  -DEXPECT=${NETLOOM_SYM}/placed/units/kicad10.kicad_sch
                  "-DOPS=symbol ${NETLOOM_PARTS} Dual 50.8 50.8 0 1 U1 symbol ${NETLOOM_PARTS} Dual 76.2 50.8 0 2 U1 field U1A Footprint Package_SO:SOIC-8_3.9x4.9mm_P1.27mm field U1B Value LM358"
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )

# Bulk annotation ("Annotate Schematic"): X order keeping existing references (R2), and Y order
# resetting all; multi-unit parts, power symbols (#PWR01), and a sub-sheet used twice. Expected
# outputs checked by hand and with KiCad 10 ERC/netlist; undo restores every file byte for byte.
set( NETLOOM_ANNOTATE ${CMAKE_SOURCE_DIR}/samples/annotate )
foreach( file annotate sub )
    add_test( NAME sch_annotate_x_${file}
              COMMAND ${CMAKE_COMMAND}
                      -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_ANNOTATE}/input/annotate.kicad_sch
                      -DOUT=${CMAKE_BINARY_DIR}/sch_annotate/x_${file}
                      -DEXPECT=${NETLOOM_ANNOTATE}/expect_x/${file}.kicad_sch
                      "-DOPS=annotate x"
                      -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )
    add_test( NAME sch_annotate_y_reset_${file}
              COMMAND ${CMAKE_COMMAND}
                      -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_ANNOTATE}/input/annotate.kicad_sch
                      -DOUT=${CMAKE_BINARY_DIR}/sch_annotate/y_reset_${file}
                      -DEXPECT=${NETLOOM_ANNOTATE}/expect_y_reset/${file}.kicad_sch
                      "-DOPS=annotate y reset"
                      -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )
endforeach()
# a duplicate (R3 renamed R1): the first R1 in X order keeps its number, the other gets the
# lowest free one, which gives the X result back
add_test( NAME sch_annotate_duplicate
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_ANNOTATE}/expect_x/annotate.kicad_sch
                  -DOUT=${CMAKE_BINARY_DIR}/sch_annotate/duplicate
                  -DEXPECT=${NETLOOM_ANNOTATE}/expect_x/annotate.kicad_sch
                  "-DOPS=field R3 Reference R1 annotate x"
                  -P ${CMAKE_SOURCE_DIR}/tools/sch_symbol.cmake )
add_test( NAME sch_annotate_no_change
          COMMAND kpcli schedit ${NETLOOM_ANNOTATE}/expect_x/annotate.kicad_sch
                  ${CMAKE_BINARY_DIR}/sch_annotate/no_change annotate x )
set_tests_properties( sch_annotate_no_change PROPERTIES PASS_REGULAR_EXPRESSION "annotate x \\(0 changed\\) \\[\\]: ok" )

# a tap snaps like a wire end (kp_sch_snap): onto a wire at a grid point, else the grid, onto a
# pin (KiCad 10's ERC: a flag put there this way clears the pin's "not connected"); a second
# flag on the same pin is refused
add_test( NAME sch_snap
          COMMAND kpcli schedit ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_sch ${CMAKE_BINARY_DIR}/sch_snap
                  snapjunction 80.1 106.4 snapjunction 20.1 20.3 snapnoconnect 171.85 130.5 )
set_tests_properties( sch_snap PROPERTIES PASS_REGULAR_EXPRESSION
                      "-> 80.01,106.68 \\[kind 3\\].*-> 20.32,20.32 \\[kind 0\\].*-> 171.45,130.81 \\[kind 1\\]: FAILED No change" )

# an old file is refused, not damaged
add_test( NAME sch_add_symbol_old
          COMMAND kpcli schedit ${NETLOOM_SYM}/kicad7.kicad_sch ${CMAKE_BINARY_DIR}/sch_add_symbol/7
                  symbol ${NETLOOM_PARTS} Part 50.8 50.8 )
set_tests_properties( sch_add_symbol_old PROPERTIES PASS_REGULAR_EXPRESSION "FAILED This sheet was saved by KiCad 7" )

# Schematic ERC: synthetic fixtures per check family (checked against KiCad 10 CLI, except
# duplicate_reference / unannotated which kicad-cli skips).
set( NETLOOM_ERC ${CMAKE_SOURCE_DIR}/samples/erc )
add_test( NAME erc_pins COMMAND kpcli erc ${NETLOOM_ERC}/pins.kicad_sch )
set_tests_properties( erc_pins PROPERTIES
    PASS_REGULAR_EXPRESSION
    "pin_not_connected +E \\(25\\.4000, 22\\.8600\\).*pin_not_driven +E \\(76\\.2000, 25\\.4000\\).*Symbol U1 Pin 1.*pin_to_pin +E \\(50\\.8000, 50\\.8000\\).*pin_to_pin +W \\(50\\.8000, 76\\.2000\\).*pin_to_pin +W \\(50\\.8000, 101\\.6000\\).*Symbol U7 Pin 1.*erc: 3 errors, 2 warnings[\r\n]+count pin_not_connected 1[\r\n]+count pin_not_driven 1[\r\n]+count pin_to_pin 3"
    FAIL_REGULAR_EXPRESSION "Symbol U8 Pin 1|no_connect_connected" )

add_test( NAME erc_labels COMMAND kpcli erc ${NETLOOM_ERC}/labels.kicad_sch )
set_tests_properties( erc_labels PROPERTIES
    PASS_REGULAR_EXPRESSION
    "label_dangling +E \\(25\\.4000, 25\\.4000\\).*FLOAT_LBL.*isolated_pin_label +W \\(63\\.5000, 22\\.8600\\).*ISO_LBL.*single_global_label +W \\(63\\.5000, 83\\.8200\\).*ONLY_ONCE.*similar_labels +W.*CLK.*clk.*multiple_net_names +W \\(55\\.8800, 53\\.3400\\).*Both NET_A and NET_B.*erc: 1 errors, 7 warnings[\r\n]+count isolated_pin_label 1[\r\n]+count label_dangling 1[\r\n]+count multiple_net_names 1[\r\n]+count similar_labels 4[\r\n]+count single_global_label 1"
    FAIL_REGULAR_EXPRESSION "NC_LBL" )

add_test( NAME erc_wires_nc COMMAND kpcli erc ${NETLOOM_ERC}/wires_nc.kicad_sch )
set_tests_properties( erc_wires_nc PROPERTIES
    PASS_REGULAR_EXPRESSION
    "no_connect_dangling +W \\(25\\.4000, 38\\.1000\\).*no_connect_connected +W \\(50\\.8000, 27\\.9400\\).*Symbol R1 Pin 2.*wire_dangling +E \\(25\\.4000, 25\\.4000\\).*wire_dangling +E \\(88\\.9000, 80\\.6450\\).*Wire to bus entry.*endpoint_off_grid +W \\(76\\.2000, 80\\.6450\\).*Horizontal Bus.*erc: 3 errors, 12 warnings[\r\n]+count endpoint_off_grid 5[\r\n]+count no_connect_connected 1[\r\n]+count no_connect_dangling 1[\r\n]+count pin_not_connected 1[\r\n]+count unconnected_wire_endpoint 5[\r\n]+count wire_dangling 2"
    FAIL_REGULAR_EXPRESSION "Symbol U1" )

add_test( NAME erc_hierarchy COMMAND kpcli erc ${NETLOOM_ERC}/hierarchy.kicad_sch )
set_tests_properties( erc_hierarchy PROPERTIES
    PASS_REGULAR_EXPRESSION
    "isolated_pin_label +W \\(50\\.8000, 38\\.1000\\).*EXTRA_HLBL.*\\[/\\] hier_label_mismatch +E \\(50\\.8000, 40\\.6400\\).*EXTRA_PIN.*\\[/Sub/\\] hier_label_mismatch +E \\(50\\.8000, 38\\.1000\\).*EXTRA_HLBL.*different_unit_net +E \\(101\\.6000, 35\\.5600\\).*missing_unit +W \\(152\\.4000, 30\\.4800\\).*U2.*erc: 3 errors, 2 warnings[\r\n]+count different_unit_net 1[\r\n]+count hier_label_mismatch 2[\r\n]+count isolated_pin_label 1[\r\n]+count missing_unit 1"
    FAIL_REGULAR_EXPRESSION "NC_PORT|no_connect_connected" )

add_test( NAME erc_power COMMAND kpcli erc ${NETLOOM_ERC}/power.kicad_sch )
set_tests_properties( erc_power PROPERTIES
    PASS_REGULAR_EXPRESSION
    "power_pin_not_driven +E \\(25\\.4000, 25\\.4000\\).*#PWR01.*pin_to_pin +E \\(101\\.6000, 25\\.4000\\).*Power output and Power output.*erc: 2 errors, 0 warnings[\r\n]+count pin_to_pin 1[\r\n]+count power_pin_not_driven 1"
    FAIL_REGULAR_EXPRESSION "#PWR02|U2" )

add_test( NAME erc_references COMMAND kpcli erc ${NETLOOM_ERC}/references.kicad_sch )
set_tests_properties( erc_references PROPERTIES
    PASS_REGULAR_EXPRESSION
    "duplicate_reference +E \\(50\\.8000, 25\\.4000\\).*Duplicate reference R1.*unannotated +E \\(76\\.2000, 25\\.4000\\).*Symbol R\\?.*erc: 2 errors, 0 warnings[\r\n]+count duplicate_reference 1[\r\n]+count unannotated 1"
    FAIL_REGULAR_EXPRESSION "Symbol U1|#PWR|missing_unit" )

add_test( NAME erc_project_rules COMMAND kpcli erc ${NETLOOM_ERC}/project_rules.kicad_sch )
set_tests_properties( erc_project_rules PROPERTIES
    PASS_REGULAR_EXPRESSION
    "pin_not_connected +X \\(25\\.4000, 22\\.8600\\).*Symbol R1 Pin 1.*pin_not_connected +W \\(25\\.4000, 27\\.9400\\).*Symbol R1 Pin 2.*pin_to_pin +W \\(63\\.5000, 25\\.4000\\).*Input and Input.*erc: 0 errors, 2 warnings, 1 exclusions[\r\n]+count pin_not_connected 1[\r\n]+count pin_to_pin 1"
    FAIL_REGULAR_EXPRESSION "endpoint_off_grid|unconnected_wire_endpoint" )

# Fabrication files written for a board must read back as a Gerber board (folder and zip).
add_test( NAME fab_gerber_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC} -DOUT=${CMAKE_BINARY_DIR}/fab_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/fab_roundtrip.cmake )

# bill of materials from the schematic: three sheets of one file (one DNP, one left out), two units, a
# variable as value; the expected list is KiCad 10's (tools/oracle/bom_compare.py)
add_test( NAME sch_bom
          COMMAND ${CMAKE_COMMAND} -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${CMAKE_SOURCE_DIR}/samples/calc/bom
                  -DOUT=${CMAKE_BINARY_DIR}/sch_bom -P ${CMAKE_SOURCE_DIR}/tools/sch_bom.cmake )
add_test( NAME fab_presets
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_PIC} -DOUT=${CMAKE_BINARY_DIR}/fab_presets
                  -P ${CMAKE_SOURCE_DIR}/tools/fab_presets.cmake )

# PDF output: pages, true size, the file's own structure (compared with KiCad's by tools/oracle/pdf_check.py)
add_test( NAME pdf_output
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DPCB=${NETLOOM_PIC} -DSCH=${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_sch
                  -DBRD=${CMAKE_SOURCE_DIR}/samples/eagle/qwiic_button.brd
                  -DOUT=${CMAKE_BINARY_DIR}/pdf_output -P ${CMAKE_SOURCE_DIR}/tools/pdf_output.cmake )

# Update PCB from Schematic: nothing to do on the sample; an edit is applied and then up to date.
add_test( NAME sch2pcb_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DSCH=${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_sch
                  -DPCB=${NETLOOM_PIC} -DOUT=${CMAKE_BINARY_DIR}/sch2pcb_roundtrip
                  -DFPLIB=${CMAKE_SOURCE_DIR}/samples/testlib
                  -P ${CMAKE_SOURCE_DIR}/tools/sch2pcb_roundtrip.cmake )

add_test( NAME place_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DFP=${CMAKE_SOURCE_DIR}/samples/netloom_test.kicad_mod
                  -DOUT=${CMAKE_BINARY_DIR}/place_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/place_roundtrip.cmake )

# Eagle board and schematic (view only): they load, the nets are as checked against KiCad, and
# the KiCad files "kpcli convert" writes give the same.
add_test( NAME eagle_samples
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DDIR=${CMAKE_SOURCE_DIR}/samples/eagle
                  -DOUT=${CMAKE_BINARY_DIR}/eagle_samples
                  -P ${CMAKE_SOURCE_DIR}/tools/eagle_samples.cmake )
add_test( NAME libgen_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DSPECS=${CMAKE_SOURCE_DIR}/samples/libgen
                  -DOUT=${CMAKE_BINARY_DIR}/libgen_roundtrip
                  -P ${CMAKE_SOURCE_DIR}/tools/libgen_roundtrip.cmake )

# YH0 impedance calculator against KiCad 10's calculator (tools/oracle/transline_ref.cpp).
# Coupled stripline is checked against the field solver instead (KiCad's model is off there,
# see docs/allegro-denklik.md).
add_test( NAME impedance_vectors
          COMMAND kpcli zcheck ${CMAKE_SOURCE_DIR}/samples/calc/impedance_kicad10.txt
                  --kinds ms,ms_w,sl,sl_w,cms,cms_w )

# YH0 stripline accuracy against a 2-D field solver (centred and off-centre, single and coupled)
add_test( NAME stripline_field
          COMMAND kpcli zcheck ${CMAKE_SOURCE_DIR}/samples/calc/stripline_field.txt 4 )

# YH0 field solver (covered microstrip, coplanar waveguide) against exact limits and an
# independent solver run; the covered-microstrip closed form against the same field values
add_test( NAME line_field
          COMMAND kpcli zcheck ${CMAKE_SOURCE_DIR}/samples/calc/line_field.txt 0.5
                  --kinds fcvms,cpw,cpwg,fcvms_w,cpw_w,cpwg_w )
add_test( NAME covered_microstrip
          COMMAND kpcli zcheck ${CMAKE_SOURCE_DIR}/samples/calc/line_field.txt 3.5 --kinds cvms,cvms_w )

# YH0 selection info: a picked track shows its impedance and delay from the board's stackup
# (0.8 mm on F.Cu over 1.51 mm FR4: kpcli zcalc 'ms 4.5 1.51 0.035 0.8 1e9' = 90.90 ohm, 58.22 ps/cm)
add_test( NAME track_impedance
          COMMAND kpcli pick ${CMAKE_SOURCE_DIR}/samples/pic_programmer.kicad_pcb 110.49 121.5 )
set_tests_properties( track_impedance PROPERTIES
                      PASS_REGULAR_EXPRESSION "Impedance\t90\\.9 Ω · microstrip\nDelay\t27\\.8 ps" )

# YH0 net class impedance: targets written as per-layer width rules after a user rule (4-layer
# stackup: microstrip and stripline, single-ended and pair, a class name that cannot be quoted),
# then removed again: the user's file comes back byte for byte. KiCad 10 applies these rules as
# intended: tools/oracle/zrules_check.py.
add_test( NAME zrules_write
          COMMAND kpcli zrules ${CMAKE_SOURCE_DIR}/samples/calc/stackup/rogers.kicad_pcb
                  --pro ${CMAKE_SOURCE_DIR}/samples/calc/zrules/zr.kicad_pro
                  --dru ${CMAKE_SOURCE_DIR}/samples/calc/zrules/user.kicad_dru
                  --target "HS 50 100 0.15 5" --target "USB 0 90 0.2 10" --target "it's 60 0 0 5"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/zrules/expected.kicad_dru )
# YH0 stackup editor: values patched into the file's stackup (single-line layers, sublayers,
# "locked" kept, a mask without material gets one so KiCad keeps its er), a board without a
# stackup gets KiCad's default with the change; the rest of the file is untouched, the board
# thickness follows, one undo gives the input back. KiCad 10 reads the results the same:
# tools/oracle/stackup_edit_check.py.
add_test( NAME stackup_edit_sublayers
          COMMAND kpcli stackupedit ${CMAKE_SOURCE_DIR}/samples/calc/stackup/sublayers.kicad_pcb
                  ${CMAKE_BINARY_DIR}/stackup_edit_sublayers.kicad_pcb
                  --set "dielectric 1|1|0.09|RO4003C|3.55|0.0027" --set "dielectric 1|2|0.06|1080|3.91|-"
                  --set "dielectric 2|0|1|-|-|-" --set "F.Mask|0|-|-|3.8|-" --finish "HAL lead-free"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/stackup_edit/sublayers_expected.kicad_pcb )
add_test( NAME stackup_edit_default
          COMMAND kpcli stackupedit ${CMAKE_SOURCE_DIR}/samples/calc/stackup/default_4.kicad_pcb
                  ${CMAKE_BINARY_DIR}/stackup_edit_default.kicad_pcb
                  --set "dielectric 2|0|0.2|7628|4.4|-" --set "B.Cu|0|0.07|-|-|-"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/stackup_edit/default_4_expected.kicad_pcb )
add_test( NAME stackup_edit_reject
          COMMAND kpcli stackupedit ${CMAKE_SOURCE_DIR}/samples/calc/stackup/default_4.kicad_pcb
                  ${CMAKE_BINARY_DIR}/stackup_edit_reject.kicad_pcb --set "F.SilkS|0|0.1|-|-|-" )
set_tests_properties( stackup_edit_reject PROPERTIES PASS_REGULAR_EXPRESSION "FAILED: F.SilkS has no thickness" )
# YH0: .kicad_dru custom rules in the DRC (per item against KiCad 10: tools/oracle/dru_drc_check.py)
add_test( NAME dru_drc
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/dru/syn.kicad_pcb --quiet )
set_tests_properties( dru_drc PROPERTIES PASS_REGULAR_EXPRESSION
    "not applied by Netloom: hs clearance: condition on a second item \\(B\\.\\)\\.'[\r\n]+count drill_out_of_range 2[\r\n]+.*count microvia_drill_out_of_range 2[\r\n]+.*count track_width 88[\r\n]+.*count via_diameter 5" )
add_test( NAME dru_drc_rule
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/dru/syn.kicad_pcb )
set_tests_properties( dru_drc_rule PROPERTIES PASS_REGULAR_EXPRESSION
    "track_width +W \\(90\\.0000, 20\\.5000\\) actual=0\\.2500 req=0\\.2032 \\| Track width too large: 0\\.250 mm, maximum 0\\.203 mm · rule clk inner" )
# YH1: differential pair gap / uncoupled length and the pair clearance rule (against KiCad 10:
# tools/oracle/dp_drc_check.py, case "fixture")
# YH2: length, skew and via count rules of the .kicad_dru (values from KiCad 10, tools/oracle/length_check.py)
add_test( NAME length_values
          COMMAND kpcli lengths ${CMAKE_SOURCE_DIR}/samples/calc/length/length.kicad_pcb )
set_tests_properties( length_values PROPERTIES PASS_REGULAR_EXPRESSION
    "20\\.1416 [^\r\n]*kinks[\r\n].*27\\.6588 [^\r\n]*two_inner_vias[\r\n].*21\\.5450 [^\r\n]*near_via[\r\n].*21\\.7340 [^\r\n]*die[\r\n]" )
add_test( NAME length_limits_write # limits of net classes as rules; the user's own rules stay
          COMMAND kpcli zrules ${CMAKE_SOURCE_DIR}/samples/usb-pair.kicad_pcb --pro ${CMAKE_SOURCE_DIR}/samples/usb-pair.kicad_pro
                  --dru ${CMAKE_SOURCE_DIR}/samples/calc/zrules/user.kicad_dru --limits "Lanes 52 53 0.1 1 2" --limits "USB 0 30 0 1 -1"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/length/written.kicad_dru )
add_test( NAME length_limits_remove
          COMMAND kpcli zrules ${CMAKE_SOURCE_DIR}/samples/usb-pair.kicad_pcb --pro ${CMAKE_SOURCE_DIR}/samples/usb-pair.kicad_pro
                  --dru ${CMAKE_SOURCE_DIR}/samples/calc/length/written.kicad_dru --limits "Lanes 0 0 0 1 -1" --limits "USB 0 0 0 1 -1"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/zrules/user.kicad_dru )
add_test( NAME length_rules
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/length/length.kicad_pcb --lengths )
set_tests_properties( length_rules PROPERTIES PASS_REGULAR_EXPRESSION
    "LEN\tskew\t/USB_N\tpairs\terror\t1\\.0000\t0\\.3000\t/USB_P.*count length_out_of_range 12[\r\n]+count skew_out_of_range 1[\r\n]+count too_many_vias 2" )
add_test( NAME dp_drc
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/dp/pairs.kicad_pcb --quiet )
set_tests_properties( dp_drc PROPERTIES PASS_REGULAR_EXPRESSION
    "count clearance 8[\r\n]+count diff_pair_gap_out_of_range 5[\r\n]+count diff_pair_uncoupled_length_too_long 11" )
add_test( NAME dp_drc_arc
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/dp/pairs.kicad_pcb )
set_tests_properties( dp_drc_arc PROPERTIES PASS_REGULAR_EXPRESSION
    "diff_pair_gap_out_of_range E \\(100\\.0000, 9\\.5500\\) actual=0\\.2500 req=0\\.2000 \\| Differential pair gap out of range: 0\\.250 mm, maximum 0\\.200 mm · rule both" )
add_test( NAME dp_clearance
          COMMAND kpcli drc ${CMAKE_SOURCE_DIR}/samples/calc/dp/pairs.kicad_pcb )
set_tests_properties( dp_clearance PROPERTIES PASS_REGULAR_EXPRESSION
    "clearance +E \\(30\\.0000, 30\\.2000\\) actual=0\\.1250 req=0\\.1500 \\| Clearance violation" )
add_test( NAME dp_pick
          COMMAND kpcli pick ${CMAKE_SOURCE_DIR}/samples/calc/dp/pairs.kicad_pcb 30 10.35 )
set_tests_properties( dp_pick PROPERTIES PASS_REGULAR_EXPRESSION "Net\tDP_N[\r\n]+Differential pair\tDP_P" )
add_test( NAME zrules_remove
          COMMAND kpcli zrules ${CMAKE_SOURCE_DIR}/samples/calc/stackup/rogers.kicad_pcb
                  --pro ${CMAKE_SOURCE_DIR}/samples/calc/zrules/zr.kicad_pro
                  --dru ${CMAKE_SOURCE_DIR}/samples/calc/zrules/expected.kicad_dru
                  --target "HS 0 0 0 5" --target "USB 0 0 0 5"
                  --expect ${CMAKE_SOURCE_DIR}/samples/calc/zrules/user.kicad_dru )

# YH0 stackup: parsed layers, KiCad's default stack and the trace geometry per copper layer
# (expected outputs checked against KiCad 10 with tools/oracle/stackup_compare.py).
add_test( NAME stackup_samples
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DDIR=${CMAKE_SOURCE_DIR}/samples/calc/stackup
                  -P ${CMAKE_SOURCE_DIR}/tools/stackup_check.cmake )

# A teardrops child written without its '(' ("(curved_edges no)filter_ratio 0.9)", as in KiCad
# 10's RoyalBlue54L-Feather demo): KiCad reads it as (filter_ratio 0.9) and so must we, both in
# the board reader and in the editable document (edits, then undo, give back the file).
# KiCad 10's pcbnew reads the same items from this file.
set( NETLOOM_TEARDROP_PAREN ${CMAKE_SOURCE_DIR}/samples/calc/parse/teardrop_paren.kicad_pcb )
add_test( NAME parse_teardrop_paren COMMAND kpcli stats ${NETLOOM_TEARDROP_PAREN} )
set_tests_properties( parse_teardrop_paren PROPERTIES PASS_REGULAR_EXPRESSION
    "footprints: 3  pads: 6  tracks: 2  arcs: 0  vias: 1  zones: 1 " )
add_test( NAME edit_teardrop_paren
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${NETLOOM_TEARDROP_PAREN}
                  -DOUT=${CMAKE_BINARY_DIR}/teardrop_paren_roundtrip.kicad_pcb
                  -P ${CMAKE_SOURCE_DIR}/tools/edit_roundtrip.cmake )
# library packs: every file of the sample library comes back byte for byte, damaged packs are refused
add_test( NAME libpack_roundtrip
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DLIB=${CMAKE_SOURCE_DIR}/samples/testlib
                  -DOUT=${CMAKE_BINARY_DIR}/testlib.nlpack
                  -P ${CMAKE_SOURCE_DIR}/tools/libpack_check.cmake )
# 3D models: every model of a small pack decodes, survives a second encoding, damaged copies do no harm
set( NETLOOM_MODELS ${CMAKE_SOURCE_DIR}/samples/calc/models.nlpack )

# STEP output for mechanical CAD (compared with KiCad's by tools/oracle/step_check.py)
add_test( NAME step_output
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DPCB=${NETLOOM_PIC} -DMODELS=${NETLOOM_MODELS} -DREADER=${NETLOOM_STEP_FOUND}
                  -DOUT=${CMAKE_BINARY_DIR}/step_output -P ${CMAKE_SOURCE_DIR}/tools/step_output.cmake )

add_test( NAME model3d_codec COMMAND kpcli libpack checkmodels ${NETLOOM_MODELS} )
# VRML models: places, mirrored and concave faces, colours per face, KiCad's rule for the unit; damaged copies do no harm
add_test( NAME vrml_shapes COMMAND kpcli libpack checkmesh ${CMAKE_SOURCE_DIR}/samples/calc/mesh/models/shapes.wrl )
set_tests_properties( vrml_shapes PROPERTIES PASS_REGULAR_EXPRESSION
                      "colours=3 triangles=72 volume=270.193 box=-7.620 0.000 0.000 25.400 15.240 2.540.*damaged copies=" )
# the same for an L of 4 mm3 as OBJ (with a loose face below it) and as binary and text STL
add_test( NAME mesh_obj COMMAND kpcli libpack checkmesh ${CMAKE_SOURCE_DIR}/samples/calc/mesh/models/ell.obj )
set_tests_properties( mesh_obj PROPERTIES PASS_REGULAR_EXPRESSION
                      "colours=4 triangles=22 volume=3.833 box=0.000 0.000 -1.000 3.000 2.000 1.000.*damaged copies=" )
foreach( NETLOOM_STL ell text )
    add_test( NAME mesh_stl_${NETLOOM_STL}
              COMMAND kpcli libpack checkmesh ${CMAKE_SOURCE_DIR}/samples/calc/mesh/models/${NETLOOM_STL}.stl )
    set_tests_properties( mesh_stl_${NETLOOM_STL} PROPERTIES PASS_REGULAR_EXPRESSION
                          "colours=1 triangles=20 volume=4.000 box=0.000 0.000 0.000 3.000 2.000 1.000.*damaged copies=" )
endforeach()
# the 3D view: camera, then the sample boards with their parts (placement: tools/oracle/scene3d_compare.py)
add_test( NAME camera3d COMMAND kpcli check3d ${NETLOOM_PIC} )
add_test( NAME scene3d_sample
          COMMAND kpcli render3d ${NETLOOM_PIC} ${CMAKE_BINARY_DIR}/scene3d.png 160 --models ${NETLOOM_MODELS} )
set_tests_properties( scene3d_sample PROPERTIES PASS_REGULAR_EXPRESSION "parts=56 boxes=0 meshes=20 .*outline=closed" )
# the glass of the valve (U1) is an instance of its own, drawn last
add_test( NAME scene3d_sample2 COMMAND kpcli render3d ${CMAKE_SOURCE_DIR}/samples/ecc83-pp.kicad_pcb
                                       ${CMAKE_BINARY_DIR}/scene3d2.png 160 --models ${NETLOOM_MODELS} --list )
set_tests_properties( scene3d_sample2 PROPERTIES PASS_REGULAR_EXPRESSION
                      "instance.12.0.0.[^\n]*U1.*instance.12.1.0.[^\n]*U1.*boxes=0 .*outline=closed" )
# without the library pack only the two models of the project itself (samples/libs) are there
add_test( NAME scene3d_boxes COMMAND kpcli render3d ${NETLOOM_PIC} ${CMAKE_BINARY_DIR}/scene3d_boxes.png 160 )
set_tests_properties( scene3d_boxes PROPERTIES PASS_REGULAR_EXPRESSION "parts=56 boxes=54 meshes=29 .*outline=closed" )
# files that are nowhere: KiCad's resistor stands in on its pads (R1: not where the file had the lost one, R2: turned),
# KiCad's LED for a footprint that spells its name another way (D1), and a body with leads for the rest (U1)
add_test( NAME scene3d_lost_models
          COMMAND kpcli render3d ${CMAKE_SOURCE_DIR}/samples/calc/step/lost/lost.kicad_pcb
                  ${CMAKE_BINARY_DIR}/scene3d_lost.png 160 --models ${NETLOOM_MODELS} --list )
set_tests_properties( scene3d_lost_models PROPERTIES PASS_REGULAR_EXPRESSION
                      "99.7000.-101.2500.-1.4000.110.4600.-98.7500.4.1000.R1.*114.7500.-106.4600.-1.4000.117.2500.-95.7000.4.1000.R2.*98.7700.-110.9000.-0.9000.104.1700.-105.1000.13.2000.D1.*121.5000.-103.2325.1.6000.126.5000.-96.7675.3.2300.U1.*parts=4 boxes=1 " )

if( NETLOOM_STEP_FOUND )
    # STEP models inside the board and in the project's folder; one is nowhere, and PRJ2 also names a
    # file of KiCad's library that does not exist
    add_test( NAME scene3d_own_models
              COMMAND kpcli render3d ${CMAKE_SOURCE_DIR}/samples/calc/step/own_models.kicad_pcb
                      ${CMAKE_BINARY_DIR}/scene3d_own.png 160 --list )
    set_tests_properties( scene3d_own_models PROPERTIES PASS_REGULAR_EXPRESSION
                          "parts=4 boxes=1 meshes=4 triangles=52 .drawn 64. .*outline=closed.*box.NONE1" )
    # the project's CP_Radial (a block) is another part than KiCad's; KiCad's LED stands in for a lost file
    add_test( NAME scene3d_same_name
              COMMAND kpcli render3d ${CMAKE_SOURCE_DIR}/samples/calc/step/same_name/same_name.kicad_pcb
                      ${CMAKE_BINARY_DIR}/scene3d_same.png 160 --models ${NETLOOM_MODELS} --list )
    set_tests_properties( scene3d_same_name PROPERTIES PASS_REGULAR_EXPRESSION
                          "107.0000.-102.0000.1.6000.113.0000.-98.0000.4.1000.OWN1.*parts=3 boxes=0 meshes=4 " )
    # V1 names the VRML file, S1 the STEP file of the same name (another block); D1's VRML file is cut off and
    # the STEP file stands in; OLD1 is VRML 1.0, which is not read; STL1 names a STEP file that is only there as
    # STL; IN1 is a VRML file inside the board, packed with zstd
    add_test( NAME scene3d_meshes
              COMMAND kpcli render3d ${CMAKE_SOURCE_DIR}/samples/calc/mesh/mesh.kicad_pcb
                      ${CMAKE_BINARY_DIR}/scene3d_meshes.png 160 --list )
    set_tests_properties( scene3d_meshes PROPERTIES PASS_REGULAR_EXPRESSION
                          "98.5400.-100.0000.1.6000.101.0800.-97.4600.4.1400.V1.*103.0000.-102.0000.1.6000.109.0000.-98.0000.4.1000.S1.*113.0000.-102.0000.1.6000.119.0000.-98.0000.4.1000.D1.*106.0000.-115.0000.1.6000.109.0000.-113.0000.2.6000.STL1.*118.5400.-115.0000.1.6000.121.0800.-112.4600.4.1400.IN1.*parts=8 boxes=1 .*box.OLD1" )
    add_test( NAME step_converter
              COMMAND "${NETLOOM_CARGO}" test --release --lib --locked
                      --manifest-path ${CMAKE_SOURCE_DIR}/core/step/Cargo.toml --target-dir ${CMAKE_BINARY_DIR}/step-test )
endif()
# Zone fills: boards filled by KiCad 10 (tools/oracle/zone_fill_fixture.py), filled again here
foreach( NETLOOM_ZONES pour planes )
    add_test( NAME zone_fill_${NETLOOM_ZONES}
              COMMAND kpcli zonefill ${CMAKE_SOURCE_DIR}/samples/calc/zones/${NETLOOM_ZONES}.kicad_pcb
                      ${CMAKE_BINARY_DIR}/zones_${NETLOOM_ZONES}.kicad_pcb --check 0.5 )
endforeach()
# our own result read back and filled on one thread: the same again
add_test( NAME zone_fill_again
          COMMAND kpcli zonefill ${CMAKE_BINARY_DIR}/zones_pour.kicad_pcb ${CMAKE_BINARY_DIR}/zones_again.kicad_pcb
                  --check 0 --threads 1 )
set_tests_properties( zone_fill_pour PROPERTIES FIXTURES_SETUP zones_pour )
set_tests_properties( zone_fill_again PROPERTIES FIXTURES_REQUIRED zones_pour )
# Zone creation, property editing, outline reshaping and filling of a newly added zone
add_test( NAME zone_add
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/zones/planes.kicad_pcb
                  ${CMAKE_BINARY_DIR}/zone_add.kicad_pcb
                  zone GND In1.Cu,In2.Cu 5 10 10 45 10 50 20 45 30 10 30
                  zoneset 4 priority=4 hatch=1
                  zoneoutline 4 4 12 12 46 12 46 28 12 28
                  undo undo undo )
set_tests_properties( zone_add PROPERTIES PASS_REGULAR_EXPRESSION
    "zone GND In1\\.Cu,In2\\.Cu 5 points: ok [\r\n]+zoneset #4: ok [\r\n]+zoneoutline #4 4 points: ok [\r\n]+undo: ok[\r\n]+undo: ok[\r\n]+undo: ok[\r\n]+saved .*modified=0\\)" )
add_test( NAME zone_add_new
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/zones/planes.kicad_pcb
                  ${CMAKE_BINARY_DIR}/zone_new.kicad_pcb
                  zone GND In1.Cu,In2.Cu 5 10 10 45 10 50 20 45 30 10 30 )
add_test( NAME zone_add_fill
          COMMAND kpcli zonefill ${CMAKE_BINARY_DIR}/zone_new.kicad_pcb
                  ${CMAKE_BINARY_DIR}/zone_new_filled.kicad_pcb )
set_tests_properties( zone_add_new PROPERTIES FIXTURES_SETUP zone_new )
set_tests_properties( zone_add_fill PROPERTIES FIXTURES_REQUIRED zone_new
                      PASS_REGULAR_EXPRESSION "zones=5 .* undo=ok" )
# YH1: both tracks of a pair from one stroke (checked against KiCad 10 by tools/oracle/pair_route_check.py)
add_test( NAME pair_corner
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/corner.kicad_pcb ${CMAKE_BINARY_DIR}/pair_corner.kicad_pcb
                  pair F.Cu 0.2 0.15 0.2 4 5 10 25 10 40 20 40 30 )
set_tests_properties( pair_corner PROPERTIES PASS_REGULAR_EXPRESSION
                      "start=pad end=pad .*shorts=0 close=0 .*pair USB_N . USB_P w=0.2 gap=0.15: .*commit: ok.*unconnected 2 -> 0" )
add_test( NAME pair_class # width, gap and clearance of the pair's net class
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/corner.kicad_pcb ${CMAKE_BINARY_DIR}/pair_class.kicad_pcb
                  pair F.Cu 0 0 -1 4 5 10 25 10 40 20 40 30 )
set_tests_properties( pair_class PROPERTIES PASS_REGULAR_EXPRESSION
                      "start=pad end=pad .*shorts=0 close=0 .*pair USB_N . USB_P w=0.15 gap=0.18: .*commit: ok.*unconnected 2 -> 0" )
add_test( NAME pair_ruled # ... and what the .kicad_dru wants comes before the class
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/ruled.kicad_pcb ${CMAKE_BINARY_DIR}/pair_ruled.kicad_pcb
                  pair F.Cu 0 0 -1 4 5 10 25 10 40 20 40 30 )
set_tests_properties( pair_ruled PROPERTIES PASS_REGULAR_EXPRESSION
                      "shorts=0 close=0 .*pair USB_N . USB_P w=0.22 gap=0.3: .*commit: ok.*unconnected 2 -> 0" )
add_test( NAME pair_one_track # one track of a pair is as wide as the two together would be
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/corner.kicad_pcb ${CMAKE_BINARY_DIR}/pair_one.kicad_pcb
                  route F.Cu 0 2 5 10.5 15 10.5 )
set_tests_properties( pair_one_track PROPERTIES PASS_REGULAR_EXPRESSION "w=0.15: ok=1 .*start=pad .*commit: ok" )
add_test( NAME pair_crossed
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/crossed.kicad_pcb ${CMAKE_BINARY_DIR}/pair_crossed.kicad_pcb
                  pair F.Cu 0.2 0.15 0.2 4 5 10 25 10 40 20 40 30 )
set_tests_properties( pair_crossed PROPERTIES PASS_REGULAR_EXPRESSION
                      "ok=0 .*would cross.*commit: FAILED.*unconnected 2 -> 2" )
add_test( NAME pair_pushed
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/pushed.kicad_pcb ${CMAKE_BINARY_DIR}/pair_pushed.kicad_pcb
                  pair F.Cu 0.2 0.15 0.2 2 5 10 45 10 )
set_tests_properties( pair_pushed PROPERTIES PASS_REGULAR_EXPRESSION
                      "ok=1 blocked=0 .*shorts=0 close=0 pushed=1/3 .*commit: ok.*unconnected 2 -> 0" )
add_test( NAME pair_back
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/pair/back.kicad_pcb ${CMAKE_BINARY_DIR}/pair_back.kicad_pcb
                  pair F.Cu 0.2 0.15 0.2 2 20 10 45 10 )
set_tests_properties( pair_back PROPERTIES PASS_REGULAR_EXPRESSION
                      "start=track-end.via end=pad tracks=12 vias=2 .*shorts=0 close=0 .*commit: ok" )

# YH1: push and shove (fixtures from tools/oracle/shove_check.py --fixture, checked against KiCad 10)
add_test( NAME shove_cascade
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DIN=${CMAKE_SOURCE_DIR}/samples/calc/shove/cascade.kicad_pcb
                  -DOUT=${CMAKE_BINARY_DIR}/shove_cascade.kicad_pcb
                  -P ${CMAKE_SOURCE_DIR}/tools/shove_roundtrip.cmake )
# width, via and clearances of the net classes: B keeps 0.5 mm, whatever A's class says
add_test( NAME route_classes
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/shove/classes.kicad_pcb
                  ${CMAKE_BINARY_DIR}/route_classes.kicad_pcb route F.Cu 0 2 2 10 48 10 )
set_tests_properties( route_classes PROPERTIES PASS_REGULAR_EXPRESSION
                      "w=0.4: ok=1 .* end=track-end\\+via .* vias=1 .* close=1 pushed=0/0 .*commit: ok" )
add_test( NAME shove_classes
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/shove/classes.kicad_pcb
                  ${CMAKE_BINARY_DIR}/shove_classes.kicad_pcb shove F.Cu 0 -1 2 2 10 48 10 )
set_tests_properties( shove_classes PROPERTIES PASS_REGULAR_EXPRESSION
                      "w=0.4: ok=1 .* close=0 pushed=1/3 .*, 10.80[0-9]*\\) -> .*commit: ok" )
add_test( NAME shove_refused
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/shove/pad_in_way.kicad_pcb
                  ${CMAKE_BINARY_DIR}/shove_refused.kicad_pcb shove F.Cu 0.25 0.2 2 2 10 48 10 )
set_tests_properties( shove_refused PROPERTIES PASS_REGULAR_EXPRESSION "blocked=1 .* pushed=0/0 .*commit: FAILED" )

# Length tuning (checked against KiCad 10 by tools/oracle/tune_check.py): meanders, the plain line again
# through the pattern read back, and as far as there is room.
add_test( NAME tune_meander
          COMMAND kpcli edit ${NETLOOM_PIC} ${CMAKE_BINARY_DIR}/tune_meander.kicad_pcb tune 40 +5 untune a0 )
set_tests_properties( tune_meander PROPERTIES
                      PASS_REGULAR_EXPRESSION "37.2040 -> 42.2040 .*reached=1.*tune 40: ok.*42.2040 -> 37.2040 .*untune a0: ok" )
add_test( NAME tune_no_room
          COMMAND kpcli edit ${NETLOOM_PIC} ${CMAKE_BINARY_DIR}/tune_no_room.kicad_pcb tune 13 +5 tune 40 +5 tune 100 +60 )
set_tests_properties( tune_no_room PROPERTIES
                      PASS_REGULAR_EXPRESSION "tune 13: FAILED There is no room.*-> 313.3688 .*reached=0.*There is room for 313.368 mm only.*tune 100: ok" )

add_test( NAME tune_bad_width # a damaged file: refused at once
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/calc/length/bad_width.kicad_pcb
                  ${CMAKE_BINARY_DIR}/tune_bad_width.kicad_pcb tune 0 +5 )
set_tests_properties( tune_bad_width PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "tune 0: FAILED There is no room" )
# YH2, differential pairs (checked against KiCad 10 by tools/oracle/pair_tune_check.py): the shorter track to the length
# of the other one, both together, less than one meander adds; a pattern whose last track KiCad made one with the plain
# track after it; one whose items are no chain any more is left alone.
set( NETLOOM_LENGTH ${CMAKE_SOURCE_DIR}/samples/calc/length )
add_test( NAME tune_rule # to the length that the .kicad_dru beside the board asks for
          COMMAND kpcli edit ${CMAKE_SOURCE_DIR}/samples/usb-pair.kicad_pcb ${CMAKE_BINARY_DIR}/tune_rule.kicad_pcb
                  tunepair 2 rule )
set_tests_properties( tune_rule PROPERTIES PASS_REGULAR_EXPRESSION "LANE0_N: 49.8586 -> 52.5000 mm .*reached=1.*tunepair 2: ok" )
add_test( NAME tune_skew
          COMMAND kpcli edit ${NETLOOM_LENGTH}/length.kicad_pcb ${CMAKE_BINARY_DIR}/tune_skew.kicad_pcb
                  tuneskew 45 0 untune a1 )
set_tests_properties( tune_skew PROPERTIES PASS_REGULAR_EXPRESSION
                      "20.0000 -> 21.0000 .*reached=1.*difference -1.0000 -> -?0.0000 .*tuneskew 45: ok.*21.0000 -> 20.0000 .*untune a1: ok" )
add_test( NAME tune_pair
          COMMAND kpcli edit ${NETLOOM_LENGTH}/length.kicad_pcb ${CMAKE_BINARY_DIR}/tune_pair.kicad_pcb
                  tunepair 45 +3 untune a1 tunepair 58 +0.1 )
set_tests_properties( tune_pair PROPERTIES PASS_REGULAR_EXPRESSION
                      "21.0000 -> 24.0000 .*reached=1.*20.0000 -> 23.0000 mm, difference 1.0000 -> 1.0000 .*tunepair 45: ok.*24.0000 -> 21.0000 .*untune a1: ok.*tunepair 58: FAILED One meander makes the pair at least" )
add_test( NAME tune_merged
          COMMAND kpcli edit ${NETLOOM_LENGTH}/merged.kicad_pcb ${CMAKE_BINARY_DIR}/tune_merged.kicad_pcb
                  tuneskew a1 0.5 untune a1 )
set_tests_properties( tune_merged PROPERTIES PASS_REGULAR_EXPRESSION
                      "21.0000 -> 21.5000 mm .straight 20.0000.*reached=1.*tuneskew a1: ok.*21.5000 -> 20.0000 .*untune a1: ok.*unconnected 2 -> 2" )
add_test( NAME tune_broken
          COMMAND kpcli edit ${NETLOOM_LENGTH}/broken.kicad_pcb ${CMAKE_BINARY_DIR}/tune_broken.kicad_pcb untune a1 )
set_tests_properties( tune_broken PROPERTIES PASS_REGULAR_EXPRESSION "untune a1: FAILED The tracks of this length pattern" )

# Cross-probing: every footprint with a symbol maps both ways across the schematic hierarchy.
add_test( NAME cross_probe
          COMMAND kpcli cross ${NETLOOM_PIC} ${NETLOOM_PIC_SCH} --check )
set_tests_properties( cross_probe PROPERTIES PASS_REGULAR_EXPRESSION "check ok matched=63/63 symbols=66 mismatches=0" )

# 3D ray pick: straight-down rays from z = +50 mm hit >= 95 % of parts, before and after mesh release.
add_test( NAME pick3d
          COMMAND kpcli pick3d ${NETLOOM_PIC} --models ${NETLOOM_MODELS} --min-rate 95 )

# Project design rules and net classes (.kicad_pro): in-place edits, round-trips and refusals.
add_test( NAME rules_edit
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli>
                  -DIN=${CMAKE_SOURCE_DIR}/samples/rules_test.kicad_pro
                  -DOUT=${CMAKE_BINARY_DIR}/rules_edit
                  -P ${CMAKE_SOURCE_DIR}/tools/rules_edit.cmake )

# Footprint and symbol editor: every item of the sample parts (fields, moves, turns, undo), parts drawn
# from an empty file, and edits that must be refused.
add_test( NAME part_sweep COMMAND kpcli partsweep ${CMAKE_SOURCE_DIR}/samples/calc/parts )
add_test( NAME part_sweep_derived COMMAND kpcli partsweep ${CMAKE_SOURCE_DIR}/samples/calc/sym/Parts.kicad_sym )
add_test( NAME part_sweep_library COMMAND kpcli partsweep ${CMAKE_SOURCE_DIR}/samples/testlib )
add_test( NAME part_draw
          COMMAND ${CMAKE_COMMAND}
                  -DKPCLI=$<TARGET_FILE:kpcli> -DSAMPLES=${CMAKE_SOURCE_DIR}/samples/calc/parts
                  -DOUT=${CMAKE_BINARY_DIR}/part_edit -P ${CMAKE_SOURCE_DIR}/tools/part_edit.cmake )
add_test( NAME part_refuse
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts/Test_DIP.kicad_mod
                  !set 0 size.x 0  !set 0 size.x abc  !set 0 nothing 1  !set shapes layer Nowhere  !add line "0 0" F.Fab
                  !add rect "0 0 1 1" Nowhere  !unit 2 1  !delete reference  !undo )
# fields, a model and a setting that the file gives no value: they get one, and nothing beside them goes
add_test( NAME part_short_symbol
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts_short/Short.kicad_sym
                  set - field.Value 10k  set - field.Datasheet sheet.pdf  set - name Long  text )
set_tests_properties( part_short_symbol PROPERTIES PASS_REGULAR_EXPRESSION
                      "\"Value\" \"10k\".*\"Datasheet\" \"sheet.pdf\"[^\"]*\\(at 0 0 0\\).*\"Long_1_1\"" )
add_test( NAME part_short_footprint
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts_short/Short.kicad_mod
                  set - zone_connect 2  set - model0.path a.step  set 2 text 10k  text )
set_tests_properties( part_short_footprint PROPERTIES PASS_REGULAR_EXPRESSION
                      "zone_connect 2.*\"Value\" \"10k\"[^\"]*\\(at 0 2 0\\).*model \"a.step\"[^\"]*\\(offset" )
# a tab in a text without a size: drawing it never came to an end
add_test( NAME part_tab
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts_short/Tab.kicad_sym png part_tab.png 300 1.27 )
set_tests_properties( part_tab PROPERTIES TIMEOUT 20 )
# the name stays when the pad right behind it goes
add_test( NAME part_pad_first
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts_short/Pad_First.kicad_mod delete 0 text )
set_tests_properties( part_pad_first PROPERTIES PASS_REGULAR_EXPRESSION
                      "\\(footprint \"Pad_First\"[ \t\r\n]*\\(version 20260206\\)" )
add_test( NAME part_check
          COMMAND kpcli part ${CMAKE_SOURCE_DIR}/samples/calc/parts/Test_DIP.kicad_mod set 0-1 number 9 set 0 at.y -1.9
                  set 2 number 77 set 2 hole.x 1.7 check )
set_tests_properties( part_check PROPERTIES PASS_REGULAR_EXPRESSION "leaves no copper around it .*touch each other" )

# Calculators: the numbers of tools/oracle/calc_check.py, which has the formulas a second time.
add_test( NAME calc_tools COMMAND kpcli calccheck ${CMAKE_SOURCE_DIR}/samples/calc/tools.txt )

# A picture as a footprint: two rings in each other, a dot and a cut triangle; without its tip (4 mm2); nothing.
add_test( NAME picture COMMAND kpcli picture ${CMAKE_SOURCE_DIR}/samples/calc/picture.pgm - width=20 )
set_tests_properties( picture PROPERTIES PASS_REGULAR_EXPRESSION "inverted 0 size 20\\.0000 12\\.7[45][0-9]* pieces 4 " )
add_test( NAME picture_speck COMMAND kpcli picture ${CMAKE_SOURCE_DIR}/samples/calc/picture.pgm - width=20 speck=5 )
set_tests_properties( picture_speck PROPERTIES PASS_REGULAR_EXPRESSION "size 20\\.0000 12\\.7[45][0-9]* pieces 3 " )
add_test( NAME picture_empty COMMAND kpcli picture ${CMAKE_SOURCE_DIR}/samples/calc/picture.pgm - threshold=1 speck=400 )
set_tests_properties( picture_empty PROPERTIES PASS_REGULAR_EXPRESSION "Nothing would be drawn" )

# The PNG reader: every colour type, bit depth and filter, interlaced or not (tools/oracle/image_check.py
# writes them with the pixels they stand for), then damaged in every place.
add_test( NAME png_read COMMAND kpcli pngcheck ${CMAKE_SOURCE_DIR}/samples/calc/png/list.txt )
add_test( NAME jpeg_read COMMAND kpcli jpegcheck ${CMAKE_SOURCE_DIR}/samples/calc/jpeg/list.txt )

# Direct current in the copper of a net: a track with two pads (the ground of a sample with a zone),
# and pads that are not on the net.
add_test( NAME copper_flow COMMAND kpcli flow ${CMAKE_SOURCE_DIR}/samples/ecc83-pp.kicad_pcb GND from=P1.1
          to=P2.2:0.5,C1.2:1,R4.2:0.5 )
set_tests_properties( copper_flow PROPERTIES PASS_REGULAR_EXPRESSION
                      "P2.2 0.5 A drop 5\\.5[1-5].*C1.2 1 A drop 4\\.9[4-7].*R4.2 0.5 A drop 1\\.3[4-7]" )
add_test( NAME copper_flow_other_net COMMAND kpcli flow ${CMAKE_SOURCE_DIR}/samples/ecc83-pp.kicad_pcb GND from=P1.1
          to=P1.2:1 )
set_tests_properties( copper_flow_other_net PROPERTIES PASS_REGULAR_EXPRESSION "refused: A chosen pad is not on this net" )
# the colours of the map cover the copper of a layer, nothing twice and nothing left out
add_test( NAME copper_flow_map COMMAND kpcli flow ${CMAKE_SOURCE_DIR}/samples/ecc83-pp.kicad_pcb GND from=P1.1
          to=P2.2:0.5 map=1 )
set_tests_properties( copper_flow_map PROPERTIES PASS_REGULAR_EXPRESSION
                      "F.Cu copper 32\\.33[0-9]* mm2, drawn 32\\.33.*B.Cu copper 1278\\.6[0-9]* mm2, drawn 1278\\.6" )

# Antennas: the textbook sizes of a patch, values that must be refused, and with the field calculation in
# the build one of each kind tuned to its frequency (coarse cells, a minute together).
add_test( NAME antenna_design COMMAND kpcli antenna patch 2450 )
set_tests_properties( antenna_design PROPERTIES PASS_REGULAR_EXPRESSION "width=37.234 length=28.809 " )
add_test( NAME antenna_refuse COMMAND kpcli antenna ifa 2450 height=0 )
set_tests_properties( antenna_refuse PROPERTIES PASS_REGULAR_EXPRESSION "height=0: The value must be between" )

if( NETLOOM_STEP_FOUND )
    add_test( NAME antenna_patch COMMAND kpcli antenna patch 2450 --tune --quality 0.8 --check )
    add_test( NAME antenna_inverted_f COMMAND kpcli antenna ifa 2450 --tune --quality 0.7 --check )
    # far from its board's formula: the tuning has to find it
    add_test( NAME antenna_tuning COMMAND kpcli antenna ifa 2450 er=4.5 thickness=1.51 length=22.554 feed_at=4.079
              --tune --quality 0.6 --check )
    add_test( NAME antenna_monopole COMMAND kpcli antenna monopole 2450 --tune --quality 0.8 --check )
    # the limit of steps comes long before the fields have died away: the result has to say so
    add_test( NAME antenna_unfinished COMMAND kpcli antenna monopole 2450 --run --quality 0.5 --steps 1500 )
    set_tests_properties( antenna_unfinished PROPERTIES PASS_REGULAR_EXPRESSION "\"settled\":false" )
endif()

# Damaged files: the same 200 on every computer. Each opens or is refused, is drawn, checked and edited,
# and what was saved opens again. The first run of these ended the core in fourteen places.
function( damaged_test NAME KIND )
    list( TRANSFORM ARGN PREPEND ${CMAKE_SOURCE_DIR}/samples/ )
    add_test( NAME damaged_${NAME} COMMAND kpfuzz --limit 60 ${KIND} 0 200 ${ARGN} )
    set_tests_properties( damaged_${NAME} PROPERTIES
                          FAIL_REGULAR_EXPRESSION "CRASH;SLOW;MESH;CHANGED;BROKEN;NOTREAD;UNDO;REDO;MEMORY;LEAK" )
endfunction()

damaged_test( board board ecc83-pp.kicad_pcb calc/shove/cascade.kicad_pcb calc/shove/pad_in_way.kicad_pcb
              calc/dru/syn.kicad_pcb calc/dp/pairs.kicad_pcb calc/parse/teardrop_paren.kicad_pcb
              calc/step/own_models.kicad_pcb calc/stackup/sublayers.kicad_pcb calc/zones/pour.kicad_pcb )
damaged_test( hierarchy sch erc/hierarchy.kicad_sch erc/hierarchy_sub.kicad_sch )
damaged_test( power sch erc/power.kicad_sch )
damaged_test( labels sch erc/labels.kicad_sch )
damaged_test( rules rules calc/dru/syn.kicad_pcb calc/dru/syn.kicad_dru calc/dru/syn.kicad_pro rules_test.kicad_pro )
damaged_test( library lib calc/parts/Test_Amp.kicad_sym calc/sym/Parts.kicad_sym calc/parts/Test_DIP.kicad_mod
              netloom_test.kicad_mod libgen/dip8.json libgen/qfn16.json libgen/74hc595.json libgen/sot223.json )
damaged_test( eagle eagle eagle/qwiic_button.brd eagle/qwiic_button.sch )
