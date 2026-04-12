# 添加jsoncpp源码文件
file(GLOB JSONCPP_SRC 
    "${CMAKE_CURRENT_SOURCE_DIR}/src/lib_json/*.cpp"
)

# 添加头文件路径
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_library(jsoncpp STATIC
    ${JSONCPP_SRC}
)