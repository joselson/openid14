cmake_minimum_required(VERSION 3.21)
project(openid14 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB openid14_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM openid14_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(openid14_core STATIC ${openid14_sources})
target_include_directories(openid14_core PUBLIC src)
target_link_libraries(openid14_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus PkgConfig::LIBUSB)
target_compile_options(openid14_core PUBLIC -Wall -Wextra)

add_executable(openid14 src/main.cpp src/resources.qrc)
target_link_libraries(openid14 PRIVATE openid14_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(openid14_tests tests/openid14_tests.cpp src/resources.qrc)
target_link_libraries(openid14_tests PRIVATE openid14_core Qt6::Test)
add_test(NAME openid14_tests COMMAND openid14_tests)
set_tests_properties(openid14_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS openid14 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/openid14.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/openid14.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/openid14)
