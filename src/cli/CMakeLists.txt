file(GLOB SIMCLI_SOURCES CONFIGURE_DEPENDS *.h *.cpp)
add_library(simcli STATIC ${SIMCLI_SOURCES})
target_link_libraries(simcli PUBLIC simcore)
