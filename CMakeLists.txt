cmake_minimum_required(VERSION 3.30)
project(whatisfocus LANGUAGES CXX)

find_package(PkgConfig REQUIRED)

set(HYPRLAND_REQUIRED_VERSION "0.57.2" CACHE STRING
    "Exact Hyprland version this plugin is built against")
pkg_check_modules(HYPRLAND REQUIRED IMPORTED_TARGET GLOBAL
    "hyprland=${HYPRLAND_REQUIRED_VERSION}")

# Hyprland's pkg-config metadata does not expose every transitive header path
# needed by the installed internal headers. Keep these explicit dependencies
# attached to the targets so their include paths, definitions, and options are
# passed to the compiler in the normal way.
pkg_check_modules(HYPRLAND_EXTRA_HEADERS REQUIRED IMPORTED_TARGET GLOBAL
    pixman-1
    libdrm
)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

# Compile the complete header chain as a real object target. Do not use
# check_cxx_source_compiles() here: CMAKE_REQUIRED_FLAGS mangles pkg-config's
# CFLAGS_OTHER when definitions are emitted as separate tokens (for example
# "-D;HWY_SHARED_DEFINE"), causing CMake's nested try_compile parser to treat
# the macro name as a -D cache argument. Linking the imported pkg-config
# targets applies their include dirs/options/definitions correctly.
add_library(whatisfocus-header-check OBJECT src/whatisfocus_header_check.cpp)
target_link_libraries(whatisfocus-header-check PRIVATE
    PkgConfig::HYPRLAND
    PkgConfig::HYPRLAND_EXTRA_HEADERS
)
target_compile_features(whatisfocus-header-check PRIVATE cxx_std_26)

option(WHATISFOCUS_CUSTOM_CLOSE
    "Use WhatIsFocus's experimental non-recursive close redistribution (OFF uses native Dwindle removal)"
    OFF
)

add_library(whatisfocus SHARED src/whatisfocus.cpp)
if(WHATISFOCUS_CUSTOM_CLOSE)
    target_compile_definitions(whatisfocus PRIVATE WHATISFOCUS_CUSTOM_CLOSE=1)
    message(STATUS "WhatIsFocus close handling: experimental custom redistribution (non-recursive)")
else()
    target_compile_definitions(whatisfocus PRIVATE WHATISFOCUS_CUSTOM_CLOSE=0)
    message(STATUS "WhatIsFocus close handling: native Dwindle removeTarget()")
endif()

target_link_libraries(whatisfocus PRIVATE
    PkgConfig::HYPRLAND
    PkgConfig::HYPRLAND_EXTRA_HEADERS
)
target_compile_options(whatisfocus PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Wno-unused-parameter
    -fno-lto
    -frtti
    -fno-gnu-unique
)
set_target_properties(whatisfocus PROPERTIES
    PREFIX ""
    OUTPUT_NAME "whatisfocus"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)

# The check object must compile before plugin code, so dependency/header issues
# are reported clearly and separately from whatisfocus.cpp.
add_dependencies(whatisfocus whatisfocus-header-check)

message(STATUS "WhatIsFocus is configured for Hyprland ${HYPRLAND_REQUIRED_VERSION}")
message(STATUS "Header check is a normal compile target using the same imported dependencies as the plugin")
