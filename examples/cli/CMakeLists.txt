add_executable(offline_tts_cli
    src/main.cpp
)

target_link_libraries(offline_tts_cli PRIVATE lmui)

add_executable(offline_asr_cli
    src/offline_asr_demo.cpp
)

target_link_libraries(offline_asr_cli PRIVATE lmui)
target_compile_definitions(offline_asr_cli PRIVATE LUMI_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

set_target_properties(offline_tts_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    BUILD_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
    INSTALL_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
)

set_target_properties(offline_asr_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    BUILD_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
    INSTALL_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
)
