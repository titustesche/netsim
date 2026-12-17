cmake_minimum_required(VERSION 3.16)

project(packettracer VERSION 0.2 LANGUAGES CXX)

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
    src/app/annotationobject.h src/app/annotationobject.cpp
    src/app/topologycontroller.h src/app/topologycontroller.cpp
    src/app/simulationcontroller.h src/app/simulationcontroller.cpp
    src/app/uisettings.h src/app/uisettings.cpp
    src/app/snapping.h src/app/snapping.cpp
    src/app/snaphelper.h src/app/snaphelper.cpp
)
target_link_libraries(simapp PUBLIC simcli Qt6::Core Qt6::Gui)

qt_add_executable(apppackettracer src/app/main.cpp src/app/devtools.h src/app/devtools.cpp)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(apppackettracer
    URI packettracer
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/Btn.qml
        qml/Field.qml
        qml/DeviceIcon.qml
        qml/Toolbar.qml
        qml/DevicePalette.qml
        qml/Workspace.qml
        qml/DeviceItem.qml
        qml/LinkItem.qml
        qml/AnnotationItem.qml
        qml/PacketMarker.qml
        qml/Inspector.qml
        qml/ConfigTab.qml
        qml/CollapsibleCard.qml
        qml/TerminalView.qml
        qml/SimulationDock.qml
        qml/DiagnosticsPopup.qml
        qml/ShortcutsDialog.qml
        qml/ShortcutCapture.qml
        qml/QuickAddPopup.qml
)

set_target_properties(apppackettracer PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "NetSim"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(apppackettracer PRIVATE simapp Qt6::Quick Qt6::QuickControls2)
# The version lives only in project() above; releases add the CI run number to it.
target_compile_definitions(apppackettracer PRIVATE NETSIM_VERSION="${PROJECT_VERSION}")

# Packet Tracer template library (design §1.1): Contents/Resources/pt-library on macOS, else pt-library
# next to the executable.
file(GLOB PT_LIBRARY_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/pt-library/*.pkt")
if(APPLE)
    target_sources(apppackettracer PRIVATE ${PT_LIBRARY_FILES})
    set_source_files_properties(${PT_LIBRARY_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/pt-library)
else()
    add_custom_command(TARGET apppackettracer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources/pt-library"
                "$<TARGET_FILE_DIR:apppackettracer>/pt-library")
endif()

add_subdirectory(tests)
