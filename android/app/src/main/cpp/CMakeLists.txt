# Netloom for Android: the shared C++ core (the repository's own CMakeLists.txt, nothing copied)
# plus the JNI bindings and the OpenGL ES renderer, as one shared library.
cmake_minimum_required( VERSION 3.22.1 )
project( netloom_android CXX )

set( CMAKE_CXX_STANDARD 17 )
set( CMAKE_CXX_STANDARD_REQUIRED ON )
set( CMAKE_POSITION_INDEPENDENT_CODE ON )

get_filename_component( NETLOOM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE )
# only the kpcore library is built; the test tool and the desktop tests stay out
add_subdirectory( "${NETLOOM_ROOT}" "${CMAKE_BINARY_DIR}/netloom_core" EXCLUDE_FROM_ALL )

add_library( netloom SHARED
    board_renderer.cpp
    scene_renderer.cpp
    jni_util.cpp
    jni_board.cpp
    jni_edit.cpp
    jni_tools.cpp
    jni_library.cpp
    jni_scene.cpp
    jni_step.cpp
    jni_part.cpp
    jni_antenna.cpp
    jni_picture.cpp
    jni_flow.cpp
    jni_zones.cpp
    jni_select.cpp
    jni_draw.cpp
    jni_pdf.cpp
    jni_bom.cpp
    jni_tune.cpp
    jni_rules.cpp
)
target_compile_options( netloom PRIVATE -Wall -Wextra -Wno-unused-parameter )
target_link_libraries( netloom PRIVATE kpcore GLESv3 EGL log android )
# 16 KB memory pages (Android 15 devices)
target_link_options( netloom PRIVATE "-Wl,-z,max-page-size=16384" )
