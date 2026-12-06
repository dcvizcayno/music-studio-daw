# Test-only CLAP instrument. Built as a plain shared library with the .clap suffix,
# which our loader accepts on every OS (on macOS it also accepts real bundles).
add_library(ms_clap_test_synth MODULE ClapTestSynth.cpp)
target_link_libraries(ms_clap_test_synth PRIVATE clap)
set_target_properties(ms_clap_test_synth PROPERTIES
    PREFIX ""
    SUFFIX ".clap"
    OUTPUT_NAME "MSTestSine"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-plugins"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/test-plugins"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/test-plugins"
    CXX_VISIBILITY_PRESET hidden)
