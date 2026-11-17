cmake_minimum_required(VERSION 3.16)
project(CenterControl)

# C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)


# 后端静态库 B
add_subdirectory(control)

# UI 工程 A
add_subdirectory(control_ui)

