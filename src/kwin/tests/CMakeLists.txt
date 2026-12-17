# Test module loaded from the build tree only.
add_library(fasttab_test_driver MODULE driver.cpp metadata.json)
target_link_libraries(fasttab_test_driver PRIVATE KWin::kwin)
set_target_properties(fasttab_test_driver PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/kwin/effects/plugins"
)

# A distinct application identity is required to exercise current-app filtering.
add_executable(fasttab_xclient xclient.cpp)
target_link_libraries(fasttab_xclient PRIVATE Qt6::Widgets)
