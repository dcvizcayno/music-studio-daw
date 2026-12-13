# Test-only CLAP effect that records the host transport it is given (audit H2). Not shipped.
add_library(ms_clap_transport_probe MODULE ClapTransportProbe.cpp)
target_link_libraries(ms_clap_transport_probe PRIVATE clap)
set_target_properties(ms_clap_transport_probe PROPERTIES
    PREFIX ""
    SUFFIX ".clap"
    OUTPUT_NAME "MSTransportProbe"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-plugins"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/test-plugins"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/test-plugins"
    CXX_VISIBILITY_PRESET hidden)
