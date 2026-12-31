set(MINIAUDIO_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../../thirdparty/miniaudio)

find_package(Threads REQUIRED)

# Decoding and output device. The audio backends of the system are loaded at
# runtime, so there are no libraries to link.
add_library(sphy_miniaudio STATIC miniaudio-impl.cpp)
target_include_directories(sphy_miniaudio SYSTEM PUBLIC ${MINIAUDIO_DIR})
target_compile_definitions(sphy_miniaudio PUBLIC
    MA_NO_ENCODING
    MA_NO_ENGINE
    MA_NO_NODE_GRAPH
    MA_NO_RESOURCE_MANAGER
    MA_NO_GENERATION
)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(sphy_miniaudio PRIVATE -w)
endif()
target_link_libraries(sphy_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(APPLE)
    target_link_libraries(sphy_miniaudio PUBLIC
        "-framework CoreFoundation"
        "-framework CoreAudio"
        "-framework AudioToolbox")
endif()

# Also used by test-audio
add_library(sphy_client_audio INTERFACE)
target_sources(sphy_client_audio INTERFACE
    mixer.cpp
    sound.cpp
)
target_include_directories(sphy_client_audio
    INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(sphy_client_audio INTERFACE
    sphy_miniaudio
    concurrentqueue
)
