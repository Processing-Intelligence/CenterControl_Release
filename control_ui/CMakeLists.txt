cmake_minimum_required(VERSION 3.16)
project(Control_hmi)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Sql)
# 可选：WebEngine 用于内嵌 robot.html 点云页；未安装时自动降级，不阻断主构建
find_package(Qt5 QUIET COMPONENTS WebEngineWidgets)

# 源文件
set(HMI_SOURCES
    src/main.cpp
    src/main_window.cpp
    src/op_logger.cpp
    src/device_worker.cpp
    src/partrecorddb.cpp
    src/logindialog.cpp
    src/titleBar.cpp
    src/loginTitleBar.cpp
    src/laser_profile_page.cpp
    src/pointcloud_page.cpp
    src/robot_web_page.cpp
    src/main_window.ui
    src/logindialog.ui
)

# 头文件
set(HMI_HEADERS
    include/main_window.h
    include/op_logger.h
    include/device_worker.h
    include/device_state.h
    include/partrecorddb.h
    include/logindialog.h
    include/loginTitleBar.h
    include/titleBar.h
    include/laser_profile_page.h
    include/pointcloud_page.h
    include/robot_web_page.h
)

# Qt 资源
set(HMI_RESOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/resources/static.qrc
)

# 可执行文件
add_executable(CenterControl_hmi
    ${HMI_SOURCES}
    ${HMI_HEADERS}
    ${HMI_RESOURCES}
)

# 包含路径
target_include_directories(CenterControl_hmi
    PRIVATE
        include                     # UI 自己头
        ../control/include  # B 头文件
        ../thirdparty/include
)

# ========== 关键修复：使用完整的绝对路径 ==========
# 第三方库目录的绝对路径
set(THIRDPARTY_LIB_DIR "${CMAKE_SOURCE_DIR}/thirdparty/lib")
message(STATUS "THIRDPARTY_LIB_DIR: ${THIRDPARTY_LIB_DIR}")

# 检查库文件是否存在
if(NOT EXISTS "${THIRDPARTY_LIB_DIR}")
    message(FATAL_ERROR "第三方库目录不存在: ${THIRDPARTY_LIB_DIR}")
endif()

# 列出库文件
file(GLOB LIB_FILES "${THIRDPARTY_LIB_DIR}/*.so" "${THIRDPARTY_LIB_DIR}/*.a")
message(STATUS "找到的库文件:")
foreach(LIB ${LIB_FILES})
    get_filename_component(LIB_NAME ${LIB} NAME)
    message(STATUS "  ${LIB_NAME}")
endforeach()


# 方法B：添加链接器选项
target_link_options(CenterControl_hmi
    PRIVATE
        -L${THIRDPARTY_LIB_DIR}
        #-Wl,--verbose  # 显示链接器详细信息
)

# 在target_link_libraries中使用完整路径：
target_link_libraries(CenterControl_hmi
    PRIVATE
        Qt5::Core
        Qt5::Gui
        Qt5::Widgets
        Qt5::Sql
        # 使用完整路径
        ${THIRDPARTY_LIB_DIR}/libMvCameraControl.so
        ${THIRDPARTY_LIB_DIR}/libSR7Link.so
        ${THIRDPARTY_LIB_DIR}/libsnap7.so
        ${THIRDPARTY_LIB_DIR}/libmodbus.so
        # 你的静态库
        CenterControlTerminalLib
        # 系统库
        m
        pthread
        rt
        dl
)

# 设置RPATH
set_target_properties(CenterControl_hmi PROPERTIES
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "${THIRDPARTY_LIB_DIR}"
    INSTALL_RPATH_USE_LINK_PATH TRUE
)

# Qt WebEngine 可选接入：有则内嵌 robot.html，无则降级为系统浏览器打开
if(Qt5WebEngineWidgets_FOUND)
    message(STATUS "Qt WebEngine: FOUND -> robot.html 内嵌视图已启用")
    target_compile_definitions(CenterControl_hmi PRIVATE HAVE_WEBENGINE=1)
    target_link_libraries(CenterControl_hmi PRIVATE Qt5::WebEngineWidgets)
else()
    message(STATUS "Qt WebEngine: NOT FOUND -> 网页视图降级为系统浏览器（apt install qtwebengine5-dev 可启用）")
endif()

add_executable(test_qt test_qt.cpp)
target_link_libraries(test_qt Qt5::Widgets)

