# The STEP converter (Rust, this folder) as a static library of kpcore. Without cargo the core is
# built without it: parts whose model is not in the embedded library are boxes then, and antennas are not
# calculated (core/em is a part of the same library; it needs the crates ems and csx, which cargo fetches once).
#
# Android needs the target of each ABI once, e.g.: rustup target add aarch64-linux-android
option( NETLOOM_STEP "Convert STEP models (needs Rust)" ON )

if( NETLOOM_STEP )
    if( CMAKE_HOST_WIN32 )
        set( NETLOOM_CARGO_HINT "$ENV{USERPROFILE}/.cargo/bin" )
    else()
        set( NETLOOM_CARGO_HINT "$ENV{HOME}/.cargo/bin" )
    endif()

    # not CMAKE_FIND_ROOT_PATH: cargo belongs to the computer, not to the device
    find_program( NETLOOM_CARGO cargo HINTS "${NETLOOM_CARGO_HINT}" NO_CMAKE_FIND_ROOT_PATH )

    set( NETLOOM_RUST_TARGET "" )

    if( ANDROID )
        if( ANDROID_ABI STREQUAL "arm64-v8a" )
            set( NETLOOM_RUST_TARGET aarch64-linux-android )
        elseif( ANDROID_ABI STREQUAL "armeabi-v7a" )
            set( NETLOOM_RUST_TARGET armv7-linux-androideabi )
        elseif( ANDROID_ABI STREQUAL "x86_64" )
            set( NETLOOM_RUST_TARGET x86_64-linux-android )
        elseif( ANDROID_ABI STREQUAL "x86" )
            set( NETLOOM_RUST_TARGET i686-linux-android )
        else()
            message( FATAL_ERROR "no Rust target for ${ANDROID_ABI}" )
        endif()
    endif()

    if( NETLOOM_CARGO )
        # the standard library for the device is a separate download (rustup target add ...)
        get_filename_component( NETLOOM_RUSTC "${NETLOOM_CARGO}" DIRECTORY )
        set( NETLOOM_RUSTC_ARGS --print target-libdir )

        if( NETLOOM_RUST_TARGET )
            list( APPEND NETLOOM_RUSTC_ARGS --target ${NETLOOM_RUST_TARGET} )
        endif()

        execute_process( COMMAND "${NETLOOM_RUSTC}/rustc" ${NETLOOM_RUSTC_ARGS} OUTPUT_VARIABLE NETLOOM_RUST_LIBDIR
                         OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET )
        file( GLOB NETLOOM_RUST_STD "${NETLOOM_RUST_LIBDIR}/libstd-*.rlib" )
    endif()

    if( NETLOOM_RUST_STD )
        set( NETLOOM_STEP_FOUND ON )
    elseif( DEFINED ENV{CI} )
        message( FATAL_ERROR "The STEP converter needs Rust: rustup target add ${NETLOOM_RUST_TARGET}" )
    else()
        message( WARNING "No Rust for this device (rustup target add ${NETLOOM_RUST_TARGET}): "
                         "models in STEP files will be boxes and antennas will not be calculated" )
    endif()
endif()

if( NETLOOM_STEP_FOUND )
    set( NETLOOM_STEP_DIR "${CMAKE_CURRENT_LIST_DIR}" )
    set( NETLOOM_STEP_OUT "${CMAKE_CURRENT_BINARY_DIR}/step" )
    set( NETLOOM_STEP_ARGS build --release --lib --locked
         --manifest-path "${NETLOOM_STEP_DIR}/Cargo.toml" --target-dir "${NETLOOM_STEP_OUT}" )
    set( NETLOOM_STEP_LIB "${NETLOOM_STEP_OUT}/release/libnetloom_step.a" )

    if( NETLOOM_RUST_TARGET )
        list( APPEND NETLOOM_STEP_ARGS --target ${NETLOOM_RUST_TARGET} )
        set( NETLOOM_STEP_LIB "${NETLOOM_STEP_OUT}/${NETLOOM_RUST_TARGET}/release/libnetloom_step.a" )
    endif()

    file( GLOB NETLOOM_STEP_SOURCES CONFIGURE_DEPENDS "${NETLOOM_STEP_DIR}/src/*.rs" "${NETLOOM_STEP_DIR}/../em/src/*.rs"
          "${NETLOOM_STEP_DIR}/../em/Cargo.toml" )
    add_custom_command( OUTPUT "${NETLOOM_STEP_LIB}"
                        COMMAND "${NETLOOM_CARGO}" ${NETLOOM_STEP_ARGS}
                        DEPENDS ${NETLOOM_STEP_SOURCES} "${NETLOOM_STEP_DIR}/Cargo.toml" "${NETLOOM_STEP_DIR}/Cargo.lock"
                        COMMENT "Rust: STEP converter" VERBATIM )
    add_custom_target( netloom_step_build DEPENDS "${NETLOOM_STEP_LIB}" )
    add_dependencies( kpcore netloom_step_build )

    target_include_directories( kpcore PRIVATE "${NETLOOM_STEP_DIR}/include" "${NETLOOM_STEP_DIR}/../em/include" )
    target_compile_definitions( kpcore PRIVATE NETLOOM_STEP=1 )
    target_link_libraries( kpcore PUBLIC "${NETLOOM_STEP_LIB}" )

    # what Rust's standard library needs (rustc --print native-static-libs)
    if( WIN32 )
        target_link_libraries( kpcore PUBLIC kernel32 ntdll userenv ws2_32 dbghelp
                               api-ms-win-core-synch-l1-2-0 )
    elseif( NOT ANDROID )
        target_link_libraries( kpcore PUBLIC ${CMAKE_DL_LIBS} )
    endif()
endif()
