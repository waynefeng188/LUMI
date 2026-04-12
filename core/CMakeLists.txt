add_library(lmui STATIC
    src/rbuffer.cpp
    src/LUMIThread.cpp
    src/tts/TtsSession.cpp
    src/tts/TtsOfflineBiz.cpp
    src/asr/IatSession.cpp
    src/asr/IatSessionC.cpp
    src/asr/IatOnlineBiz.cpp
    src/asr/IatOfflineBiz.cpp
    src/asr/IatOnlineImpl.cpp
    src/asr/IatOfflineImpl.cpp
)

target_include_directories(lmui PUBLIC
    ${CMAKE_SOURCE_DIR}/core/src
    ${CMAKE_SOURCE_DIR}/core/src/tts
    ${CMAKE_SOURCE_DIR}/core/src/asr
    ${CMAKE_SOURCE_DIR}/third_party/jsoncpp/include
    ${CMAKE_SOURCE_DIR}/runtimes/mnn/include
    ${CMAKE_SOURCE_DIR}/third_party/espeak-ng/src/include
)

target_link_directories(lmui PUBLIC
    ${CMAKE_SOURCE_DIR}/runtimes/mnn/lib
    ${CMAKE_SOURCE_DIR}/runtimes/espeak_ng/lib
)

target_link_libraries(lmui PUBLIC
    MNN
    MNN_Express
    espeak-ng
    jsoncpp
    spdlog::spdlog
)
