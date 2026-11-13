cmake_minimum_required(VERSION 3.16)

project(packettracer VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core Quick QuickControls2 Test)

qt_standard_project_setup(REQUIRES 6.10)

enable_testing()

add_subdirectory(src/core)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/src/cli/terminalsession.h")
    add_subdirectory(src/cli)
endif()

add_library(simapp STATIC
    src/app/terminalobject.h src/app/terminalobject.cpp
    src/app/deviceobject.h src/app/deviceobject.cpp
    src/app/topologycontroller.h src/app/topologycontroller.cpp
    src/app/simulationcontroller.h src/app/simulationcontroller.cpp
)
target_link_libraries(simapp PUBLIC simcli Qt6::Core)

qt_add_executable(apppackettracer src/app/main.cpp)

qt_add_qml_module(apppackettracer
    URI packettracer
    QML_FILES qml/Main.qml
)

set_target_properties(apppackettracer PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(apppackettracer PRIVATE simapp Qt6::Quick Qt6::QuickControls2)

add_subdirectory(tests)
