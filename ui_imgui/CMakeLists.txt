cmake_minimum_required(VERSION 3.20)
project(vietflow_ui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Single source of truth for the version shown by the About page.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" VIETFLOW_VERSION)
string(STRIP "${VIETFLOW_VERSION}" VIETFLOW_VERSION)

set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)

if (WIN32)
    # Default: match the Rust target's CRT (rustc links the dynamic MSVC runtime
    # /MD). Use -DVIETFLOW_STATIC_CRT=ON together with
    # RUSTFLAGS="-C target-feature=+crt-static" for a fully portable exe that does
    # not need the VC++ Redistributable (roughly 0.3-0.4 MB larger).
    option(VIETFLOW_STATIC_CRT "Link the MSVC runtime statically (/MT, no VC++ redist)" ON)
    if (VIETFLOW_STATIC_CRT)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    else()
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    endif()

    add_library(vietflow_ui STATIC
        src/ui_bridge.cpp
        src/app_window.cpp
        src/config.cpp
        src/theme.cpp
        src/ui_manager.cpp
        ${IMGUI_DIR}/imgui.cpp
        ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_tables.cpp
        ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
        ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
    )

    target_include_directories(vietflow_ui PUBLIC
        src
        ${IMGUI_DIR}
        ${IMGUI_DIR}/backends
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann_json/single_include
    )

    target_compile_options(vietflow_ui PRIVATE /utf-8 /Gy /Gw /Zc:inline)

    target_compile_definitions(vietflow_ui PUBLIC
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        IMGUI_DISABLE_DEBUG_TOOLS
        IMGUI_DISABLE_OBSOLETE_KEYIO
        VIETFLOW_VERSION="${VIETFLOW_VERSION}"
    )

    # Explicit QA opt-in; normal release packaging only builds vietflow_ui.
    option(VIETFLOW_BUILD_CONFIG_TESTS "Build isolated C++ config persistence regression" OFF)
    if (VIETFLOW_BUILD_CONFIG_TESTS)
        enable_testing()
        add_executable(vietflow_config_persistence_test tests/config_persistence_test.cpp)
        target_link_libraries(vietflow_config_persistence_test PRIVATE vietflow_ui shell32)
        add_test(NAME vietflow_config_persistence COMMAND vietflow_config_persistence_test)
    endif()
elseif (UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

    set(VIETFLOW_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
    set(VIETFLOW_CORE_LIB_DIR "${VIETFLOW_ROOT}/target/release" CACHE PATH "Directory containing libvietflow_core")
    find_library(VIETFLOW_CORE_LIB
        NAMES libvietflow_core.a vietflow_core
        PATHS "${VIETFLOW_CORE_LIB_DIR}"
        NO_DEFAULT_PATH
        REQUIRED
    )

    set(EMBEDDED_FONTS_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_fonts.h")
    set(NERD_FONT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/JetBrainsMonoNerdFont-Regular.ttf")
    set(TRAY_FONT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/VietFlowTrayVE.ttf")
    add_custom_command(
        OUTPUT "${EMBEDDED_FONTS_HEADER}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
        COMMAND ${CMAKE_COMMAND}
            -DNERD_FONT_FILE=${NERD_FONT_FILE}
            -DTRAY_FONT_FILE=${TRAY_FONT_FILE}
            -DOUTPUT_HEADER=${EMBEDDED_FONTS_HEADER}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_fonts.cmake"
        DEPENDS "${NERD_FONT_FILE}" "${TRAY_FONT_FILE}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_fonts.cmake"
        COMMENT "Embedding VietFlow icon and tray fonts into binary"
    )

    add_library(vietflow_ui STATIC
        src/app_window_linux.cpp
        src/config.cpp
        src/theme.cpp
        src/ui_manager.cpp
        ${IMGUI_DIR}/imgui.cpp
        ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_tables.cpp
        ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
        ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
    )

    target_include_directories(vietflow_ui PUBLIC
        src
        ${IMGUI_DIR}
        ${IMGUI_DIR}/backends
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann_json/single_include
    )

    target_compile_options(vietflow_ui PRIVATE
        -Wall
        -Wextra
        -ffunction-sections
        -fdata-sections
    )

    target_compile_definitions(vietflow_ui PUBLIC
        IMGUI_DISABLE_DEBUG_TOOLS
        IMGUI_DISABLE_OBSOLETE_KEYIO
        VIETFLOW_VERSION="${VIETFLOW_VERSION}"
    )

    target_link_libraries(vietflow_ui PUBLIC PkgConfig::SDL2)

    add_executable(vietflow-settings
        src/main_linux.cpp
        "${EMBEDDED_FONTS_HEADER}"
    )

    target_include_directories(vietflow-settings PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )

    target_compile_options(vietflow-settings PRIVATE
        -Wall
        -Wextra
        -ffunction-sections
        -fdata-sections
    )

    target_link_options(vietflow-settings PRIVATE
        -Wl,--gc-sections
        -Wl,--exclude-libs,ALL
        $<$<CONFIG:Release>:-Wl,-s>
    )

    target_link_libraries(vietflow-settings PRIVATE
        vietflow_ui
        "${VIETFLOW_CORE_LIB}"
        dl
        pthread
        m
    )

    install(TARGETS vietflow-settings
        RUNTIME DESTINATION bin
    )
    install(FILES "${VIETFLOW_ROOT}/platforms/linux_fcitx5/data/vietflow-settings.desktop"
        DESTINATION share/applications
    )
endif()
