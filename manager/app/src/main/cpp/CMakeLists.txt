cmake_minimum_required(VERSION 3.22.1)
project(kweavectl)

add_library(kweavectl SHARED kweavectl.cpp)

target_include_directories(
    kweavectl
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../module/include
)

find_library(log-lib log)

target_link_libraries(
    kweavectl
    ${log-lib}
)
