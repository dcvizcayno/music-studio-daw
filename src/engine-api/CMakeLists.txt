# ms_engine_api: the boundary between the product and any audio engine implementation.
# Header-only, no JUCE. The UI and document model depend on this, never on JUCE engine code.
add_library(ms_engine_api INTERFACE)
target_include_directories(ms_engine_api INTERFACE include)
target_link_libraries(ms_engine_api INTERFACE ms_core)
