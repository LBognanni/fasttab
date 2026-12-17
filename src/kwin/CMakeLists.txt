cmake_minimum_required(VERSION 3.22)
project(fasttab_kwin LANGUAGES CXX)

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
set(QT_MAJOR_VERSION 6)
include(KDEInstallDirs6)

# Native effects use KWin's private ABI. Build against the running release.
find_package(Qt6 REQUIRED COMPONENTS Widgets DBus Quick)
set(FASTTAB_KWIN_VERSION "6.8.4" CACHE STRING "Exact KWin plugin ABI")
find_package(KWin ${FASTTAB_KWIN_VERSION} EXACT CONFIG REQUIRED)
find_program(ZIG zig REQUIRED)

# The X11 executable imports these same Zig modules directly. No raylib or XCB
# is linked into the core used by KWin.
set(core "${CMAKE_CURRENT_BINARY_DIR}/libfasttab_core.a")
add_custom_command(OUTPUT "${core}"
    # Never inherit the CI runner's CPU features: this code runs inside KWin.
    COMMAND "${ZIG}" build-lib "${CMAKE_CURRENT_SOURCE_DIR}/../core.zig" -mcpu=baseline
        -OReleaseSafe -fPIC -fcompiler-rt -femit-bin=${core}
    DEPENDS ../core.zig ../layout.zig ../navigation.zig
    VERBATIM
)
add_custom_target(fasttab_core DEPENDS "${core}")

set(CMAKE_AUTOMOC ON)
list(APPEND CMAKE_AUTOMOC_MACRO_NAMES KWIN_EFFECT_FACTORY_SUPPORTED_ENABLED)
add_library(fasttab MODULE fasttab.cpp fasttab.h renderer.cpp renderer.h metadata.json)
# Qt keeps resources from previously loaded modules registered until logout.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ../shaders/downsample.fs)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/downsample.fs" shader_id)
target_compile_definitions(fasttab PRIVATE FASTTAB_SHADER_PATH=":/fasttab/${shader_id}/downsample.fs")
qt_add_resources(fasttab "fasttab_shaders"
    PREFIX "/fasttab/${shader_id}"
    BASE "../shaders"
    FILES "../shaders/downsample.fs"
)
add_dependencies(fasttab fasttab_core)
target_link_libraries(fasttab PRIVATE KWin::kwin KF6::ConfigGui "${core}" ${CMAKE_DL_LIBS})
target_link_options(fasttab PRIVATE "LINKER:--exclude-libs,libfasttab_core.a" "LINKER:-z,defs")
set_target_properties(fasttab PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/kwin/effects/plugins"
)
install(TARGETS fasttab DESTINATION "${KDE_INSTALL_PLUGINDIR}/kwin/effects/plugins")

option(FASTTAB_BUILD_INTEGRATION_TESTS "Build the virtual KWin test driver" OFF)
if(FASTTAB_BUILD_INTEGRATION_TESTS)
    add_subdirectory(tests)
endif()
