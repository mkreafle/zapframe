cmake_minimum_required(VERSION 3.22)
project(zapframe VERSION 1.7.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(APP_ID net.shadoworks.Zapper)
include(GNUInstallDirs)

option(ZAPFRAME_APP "The app itself" ON)
option(ZAPFRAME_RECORDER "The recorder that runs by itself, for a server" ON)
find_package(Qt6 6.6 REQUIRED COMPONENTS Core Network Concurrent Test)
if(ZAPFRAME_APP)
find_package(Qt6 6.6 REQUIRED COMPONENTS Gui Qml Quick OpenGL DBus)
# Under qemu-user, file(GLOB) in Qt6GuiTargets.cmake can come back empty, which leaves Qt6::Gui
# without a library. Load the per-configuration files by name when that happens.
get_target_property(gui_configs Qt6::Gui IMPORTED_CONFIGURATIONS)
if(NOT "RELWITHDEBINFO" IN_LIST gui_configs AND EXISTS "${Qt6Gui_DIR}/Qt6GuiTargets-relwithdebinfo.cmake")
    message(STATUS "Qt6::Gui has no library location; loading it directly")
    get_filename_component(_IMPORT_PREFIX "${Qt6Gui_DIR}/../../../.." ABSOLUTE)
    include("${Qt6Gui_DIR}/Qt6GuiTargets-relwithdebinfo.cmake")
endif()
endif()
find_package(PkgConfig REQUIRED)
if(ZAPFRAME_APP)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(XTST REQUIRED IMPORTED_TARGET x11 xtst)
endif()
pkg_check_modules(SMB2 REQUIRED IMPORTED_TARGET libsmb2)
pkg_check_modules(AV REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil)
pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)
qt_standard_project_setup(REQUIRES 6.6)

qt_add_library(zapframecore STATIC
    src/epg.cpp src/epg.h src/channelmodel.cpp src/channelmodel.h src/reminders.cpp src/reminders.h src/xtream.cpp src/xtream.h src/hdhr.cpp src/hdhr.h src/m3u.cpp src/m3u.h
    src/discord.cpp src/discord.h src/storage.cpp src/storage.h src/tape.cpp src/tape.h src/feed.cpp src/feed.h
    src/session.cpp src/session.h src/library.cpp src/library.h src/recorder.cpp src/recorder.h src/adbreaks.cpp src/adbreaks.h src/convert.cpp src/convert.h
    src/remote.cpp src/remote.h src/httpfile.cpp src/httpfile.h)
target_link_libraries(zapframecore PUBLIC Qt6::Core Qt6::Network PRIVATE PkgConfig::SMB2 PkgConfig::ZLIB PkgConfig::AV)
target_include_directories(zapframecore PUBLIC src)

if(ZAPFRAME_RECORDER)
qt_add_library(zapframeserver STATIC src/server/server.cpp src/server/server.h src/server/source.cpp src/server/source.h)
target_link_libraries(zapframeserver PUBLIC zapframecore Qt6::Concurrent)
target_include_directories(zapframeserver PUBLIC src/server)
target_compile_definitions(zapframeserver PUBLIC APP_VERSION="${PROJECT_VERSION}")
qt_add_executable(zapframe-recorder src/server/main.cpp)
target_link_libraries(zapframe-recorder PRIVATE zapframeserver)
endif()

if(ZAPFRAME_APP)
qt_add_executable(zapframe
    src/main.cpp
    src/backend.cpp src/backend.h src/tunerfinder.cpp src/tunerfinder.h
    src/player.cpp src/player.h
    src/keepawake.cpp src/keepawake.h
    src/gamepad.cpp src/gamepad.h
    src/headset.cpp src/headset.h src/desktop.cpp src/desktop.h)
target_compile_definitions(zapframe PRIVATE APP_ID="${APP_ID}" APP_VERSION="${PROJECT_VERSION}")
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(zapframe URI Zapframe VERSION 1.0 QML_FILES
    qml/Theme.qml
    qml/Main.qml qml/LoginScreen.qml qml/BrowseScreen.qml qml/GuideScreen.qml
    qml/SettingsScreen.qml qml/WatchScreen.qml qml/Keyboard.qml qml/Field.qml
    qml/PushButton.qml qml/Hints.qml qml/Logo.qml qml/Icon.qml qml/Label.qml
    qml/Rail.qml qml/Saver.qml qml/Chip.qml
    qml/Hover.qml qml/IconButton.qml qml/ScrollHandle.qml qml/VolumeControl.qml
    qml/Prompt.qml qml/HideList.qml qml/ShareForm.qml qml/Choices.qml qml/RecordingsScreen.qml
    RESOURCES assets/GoogleSansFlex.ttf)
target_link_libraries(zapframe PRIVATE zapframecore Qt6::Gui Qt6::Qml Qt6::Quick Qt6::OpenGL
    Qt6::DBus Qt6::Concurrent PkgConfig::MPV PkgConfig::SDL3 PkgConfig::XTST)
endif()

enable_testing()
qt_add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core PRIVATE zapframecore Qt6::Test)
add_test(NAME core COMMAND test_core)
qt_add_executable(test_tape tests/test_tape.cpp)
target_link_libraries(test_tape PRIVATE zapframecore Qt6::Test)
add_test(NAME tape COMMAND test_tape)
qt_add_executable(test_recorder tests/test_recorder.cpp)
target_link_libraries(test_recorder PRIVATE zapframecore Qt6::Test)
qt_add_executable(scan EXCLUDE_FROM_ALL tests/scan.cpp)
target_link_libraries(scan PRIVATE zapframecore)
qt_add_executable(convert EXCLUDE_FROM_ALL tests/convert.cpp)
target_link_libraries(convert PRIVATE zapframecore)
add_test(NAME recorder COMMAND test_recorder)
if(ZAPFRAME_RECORDER)
qt_add_executable(test_server tests/test_server.cpp)
target_link_libraries(test_server PRIVATE zapframeserver Qt6::Test)
add_test(NAME server-recorder COMMAND test_server)
endif()

if(ZAPFRAME_APP)
install(TARGETS zapframe)
install(FILES data/${APP_ID}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/${APP_ID}.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/${APP_ID}.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES licenses/GoogleSansFlex-OFL.txt licenses/MaterialSymbols-LICENSE.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${APP_ID})
endif()
if(ZAPFRAME_RECORDER AND NOT ZAPFRAME_APP)
install(TARGETS zapframe-recorder)
endif()
