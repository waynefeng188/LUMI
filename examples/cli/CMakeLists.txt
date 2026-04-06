add_executable(offline_tts_cli
    src/main.cpp
)

target_link_libraries(offline_tts_cli PRIVATE lmui)

set_target_properties(offline_tts_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/examples/cli/dist
    BUILD_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
    INSTALL_RPATH "$ORIGIN/../../../runtimes/mnn/lib:$ORIGIN/../../../runtimes/espeak_ng/lib"
)
