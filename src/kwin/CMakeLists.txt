cmake_minimum_required(VERSION 3.22)
project(fasttab_kwin LANGUAGES CXX)

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
set(QT_MAJOR_VERSION 6)
include(KDEInstallDirs6)

# Native effects use KWin's private ABI. Build against the running release.
find_package(Qt6 REQUIRED COMPONENTS Widgets DBus Quick)
find_package(KWin 6.8.4 EXACT CONFIG REQUIRED)

set(CMAKE_AUTOMOC ON)
list(APPEND CMAKE_AUTOMOC_MACRO_NAMES KWIN_EFFECT_FACTORY_SUPPORTED_ENABLED)
add_library(fasttab MODULE fasttab.cpp fasttab.h renderer.cpp renderer.h metadata.json)
target_link_libraries(fasttab PRIVATE KWin::kwin)
set_target_properties(fasttab PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/kwin/effects/plugins"
)
install(TARGETS fasttab DESTINATION "${KDE_INSTALL_PLUGINDIR}/kwin/effects/plugins")

option(FASTTAB_BUILD_INTEGRATION_TESTS "Build the virtual KWin test driver" OFF)
if(FASTTAB_BUILD_INTEGRATION_TESTS)
    add_subdirectory(tests)
endif()
