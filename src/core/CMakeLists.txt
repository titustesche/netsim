file(GLOB SIMCORE_SOURCES CONFIGURE_DEPENDS *.h *.cpp)
add_library(simcore STATIC ${SIMCORE_SOURCES})
target_include_directories(simcore PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(simcore PUBLIC Qt6::Core)
