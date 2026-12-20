cmake_minimum_required(VERSION 3.21)
project(omelody VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Concurrent Qml Quick QuickControls2 DBus ShaderTools Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-audio-1.0)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omelody_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omelody_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omelody_core STATIC ${omelody_sources})
target_include_directories(omelody_core PUBLIC src)
target_link_libraries(omelody_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  PkgConfig::GST PkgConfig::TAGLIB PkgConfig::SQLITE3)
target_compile_options(omelody_core PUBLIC -Wall -Wextra)

add_executable(omelody src/main.cpp src/resources.qrc)
target_link_libraries(omelody PRIVATE omelody_core)
qt6_add_shaders(omelody "omelody_shaders"
  PREFIX "/shaders"
  BASE "src/shaders"
  FILES
    src/shaders/nebula.frag
    src/shaders/tunnel.frag
)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omelody_tests tests/omelody_tests.cpp src/resources.qrc)
target_link_libraries(omelody_tests PRIVATE omelody_core Qt6::Test)
qt6_add_shaders(omelody_tests "omelody_test_shaders"
  PREFIX "/shaders"
  BASE "src/shaders"
  FILES
    src/shaders/nebula.frag
    src/shaders/tunnel.frag
)
add_test(NAME omelody_tests COMMAND omelody_tests)
set_tests_properties(omelody_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# This small standalone query test uses assert, including in Release builds.
add_executable(home_recommendations_tests tests/home_recommendations_tests.cpp)
target_link_libraries(home_recommendations_tests PRIVATE omelody_core)
target_compile_options(home_recommendations_tests PRIVATE -UNDEBUG)
add_test(NAME home_recommendations_tests COMMAND home_recommendations_tests)

add_executable(mix_engine_tests tests/mix_engine_tests.cpp)
target_link_libraries(mix_engine_tests PRIVATE omelody_core)
target_compile_options(mix_engine_tests PRIVATE -UNDEBUG)
add_test(NAME mix_engine_tests COMMAND mix_engine_tests)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omelody RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omelody.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omelody.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omelody)
