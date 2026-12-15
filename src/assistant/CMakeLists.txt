# ms_assistant: the song co-producer. Tools and the conversation loop are provider-neutral;
# model providers plug in through ms::assistant::ModelClient.
add_library(ms_assistant STATIC
    src/SongTools.cpp
    src/MixTools.cpp
    src/Conversation.cpp
    src/AnthropicClient.cpp
    src/GeminiClient.cpp
    src/LocalModelClient.cpp
    src/AiConnections.cpp)
target_include_directories(ms_assistant PUBLIC include)
target_link_libraries(ms_assistant PUBLIC ms_model ms_dsp ms_juce)
ms_enable_warnings(ms_assistant)
