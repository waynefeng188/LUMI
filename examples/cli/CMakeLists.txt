add_executable(offline_tts_cli
    src/main.cpp
    ../../core/src/tts/TtsSession.cpp
    ../../core/src/tts/TtsOfflineBiz.cpp
)

target_include_directories(offline_tts_cli PRIVATE
    ${CMAKE_SOURCE_DIR}/core/src/tts
    ${CMAKE_SOURCE_DIR}/runtimes/mnn/include
    ${CMAKE_SOURCE_DIR}/third_party/espeak-ng/src/include
)

target_link_directories(offline_tts_cli PRIVATE
    ${CMAKE_SOURCE_DIR}/runtimes/mnn/lib
    ${CMAKE_SOURCE_DIR}/runtimes/espeak_ng/lib
)

target_link_libraries(offline_tts_cli PRIVATE MNN MNN_Express espeak-ng)

set_target_properties(offline_tts_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/examples/cli/dist
    BUILD_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
    INSTALL_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
)
