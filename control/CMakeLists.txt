cmake_minimum_required(VERSION 3.5.0)
project(CenterControlTerminal VERSION 10.0.0)

set(CMAKE_CXX_STANDARD 17)

include(CTest)
enable_testing()


link_directories(
        ${CMAKE_SOURCE_DIR}/thirdparty/lib
)
aux_source_directory(src DIR_SRCS)
# 策略实现位于 src/strategy 子目录；aux_source_directory 不递归，需单独收集
aux_source_directory(src/strategy DIR_STRATEGY_SRCS)
# snap7 的 C++ 封装(TS7Client)统一从 thirdparty/src 编译，使构建不再依赖 control/depend
aux_source_directory(${CMAKE_SOURCE_DIR}/thirdparty/src DIR_DEPEND_SRCS)
list(REMOVE_ITEM DIR_SRCS "CenterControl.cpp")

add_library(${PROJECT_NAME}Lib STATIC ${DIR_SRCS} ${DIR_STRATEGY_SRCS} ${DIR_DEPEND_SRCS})
target_include_directories(${PROJECT_NAME}Lib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ../thirdparty/include
        ../thirdparty/include/camera
        ../thirdparty/include/SRLink
        ../thirdparty/include/eigen-3.4.0
        ../thirdparty/include/cmdline
        ../thirdparty/include/modbus
        ../thirdparty/include/nlohmann
        ../thirdparty/include/snap7
        ../thirdparty/include/spdlog
)
target_link_libraries(${PROJECT_NAME}Lib MvCameraControl SR7Link snap7 modbus m pthread rt dl)

add_executable(${PROJECT_NAME} src/CenterControlInterface.cpp)
target_link_libraries(${PROJECT_NAME} ${PROJECT_NAME}Lib m pthread rt dl)

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++11 -Wall -fPIE")

set(CPACK_PROJECT_NAME ${PROJECT_NAME})
set(CPACK_PROJECT_VERSION ${PROJECT_VERSION})
include(CPack)
