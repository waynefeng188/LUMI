cmake_minimum_required(VERSION 3.2)

project(libwebsocket_wrapper)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC -g -Wall")

# 头文件目录
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/libwebsockets
    ${CMAKE_CURRENT_SOURCE_DIR}/../spdlog
)

# 源文件
set(LIBWEBSOCKET_WRAPPER_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/websocketClient.cpp
)

# 头文件
set(LIBWEBSOCKET_WRAPPER_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/websocketClient.h
)

# 平台检测和库路径设置
if(ANDROID)
    set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/android)
    add_definitions(-D__ANDROID__)
elseif(APPLE)
    if(IOS)
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/ios)
    else()
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/mac)
    endif()
elseif(UNIX)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64")
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/linux64)
    else()
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/linux)
    endif()
elseif(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/win64)
    else()
        set(LWS_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/win32)
    endif()
endif()

# 查找libwebsockets静态库
find_library(LIBWEBSOCKETS_LIB
    NAMES websockets_static libwebsockets_static websockets libwebsockets
    PATHS ${LWS_LIB_DIR}
    NO_DEFAULT_PATH
)

if(NOT LIBWEBSOCKETS_LIB)
    message(WARNING "libwebsockets library not found in ${LWS_LIB_DIR}, using system library")
    find_library(LIBWEBSOCKETS_LIB
        NAMES websockets_static libwebsockets_static websockets libwebsockets
    )
endif()

# 创建静态库
add_library(websocket_wrapper STATIC ${LIBWEBSOCKET_WRAPPER_SOURCES})

# 设置目标属性
set_target_properties(websocket_wrapper PROPERTIES
    OUTPUT_NAME "websocket_wrapper"
    POSITION_INDEPENDENT_CODE ON
)

# 链接libwebsockets库
if(LIBWEBSOCKETS_LIB)
    target_link_libraries(websocket_wrapper PUBLIC ${LIBWEBSOCKETS_LIB})
    message(STATUS "Linking with libwebsockets: ${LIBWEBSOCKETS_LIB}")
endif()

# 链接系统库
if(UNIX AND NOT APPLE)
    target_link_libraries(websocket_wrapper PUBLIC pthread dl)
elseif(APPLE)
    target_link_libraries(websocket_wrapper PUBLIC pthread)
elseif(WIN32)
    target_link_libraries(websocket_wrapper PUBLIC ws2_32)
endif()

# 导出头文件路径给其他模块使用
target_include_directories(websocket_wrapper PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/libwebsockets>
    $<INSTALL_INTERFACE:include>
)

# # 安装规则（可选）
# install(TARGETS websocket_wrapper
#     ARCHIVE DESTINATION lib
#     LIBRARY DESTINATION lib
#     RUNTIME DESTINATION bin
# )

# install(FILES ${LIBWEBSOCKET_WRAPPER_HEADERS}
#     DESTINATION include/websocket_wrapper
# )

# 输出配置信息
message(STATUS "========================================")
message(STATUS "WebSocket Wrapper Configuration:")
message(STATUS "  Platform: ${CMAKE_SYSTEM_NAME}")
message(STATUS "  Processor: ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "  Library Dir: ${LWS_LIB_DIR}")
message(STATUS "  libwebsockets: ${LIBWEBSOCKETS_LIB}")
message(STATUS "========================================")

