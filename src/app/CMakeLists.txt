juce_add_gui_app(MusicStudio
    PRODUCT_NAME "Music Studio"
    COMPANY_NAME "Danyel OZ"
    BUNDLE_ID "com.danyeloz.musicstudio"
    VERSION ${PROJECT_VERSION}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Music Studio records audio from your inputs only when you press Record or Measure.")

target_sources(MusicStudio PRIVATE
    Main.cpp
    MainComponent.cpp)

target_link_libraries(MusicStudio PRIVATE ms_engine_juce ms_juce)

target_compile_definitions(MusicStudio PRIVATE MS_VERSION_STRING="${PROJECT_VERSION}")

ms_enable_warnings(MusicStudio)
