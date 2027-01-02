cmake_minimum_required(VERSION 3.20)
project(ZontoVolcano VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(APPLE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
  # libarchive is keg-only on Homebrew.
  list(APPEND CMAKE_PREFIX_PATH /opt/homebrew/opt/libarchive /usr/local/opt/libarchive /opt/homebrew /usr/local)
endif()

find_package(SDL2 REQUIRED CONFIG)
find_package(SDL2_ttf REQUIRED CONFIG)
find_package(SDL2_image REQUIRED CONFIG)
find_package(CURL REQUIRED)
find_package(LibArchive REQUIRED)

set(VOS_SOURCES
  src/main.cpp
  src/app.cpp
  src/app_ui.cpp
  src/util.cpp
  src/sha256.cpp
  src/http.cpp
  src/api.cpp
  src/auth.cpp
  src/auth_device.cpp
  src/qr.cpp
  src/tokenstore.cpp
  src/installer.cpp
  src/extract.cpp
  src/runner.cpp
  src/webview.cpp
  src/webview_util.cpp
  src/input.cpp
  src/chord.cpp
  src/gfx.cpp
  src/art.cpp
  src/background.cpp
  src/widgets.cpp
  src/osk.cpp
  src/pages.cpp
  src/bridge.cpp
  src/overlay.cpp
  src/overlay_sdl.cpp
  src/cmd.cpp
  src/prefs.cpp
  src/sfx.cpp
  src/sysctl.cpp
  src/netctl.cpp
  src/system_pages.cpp
  src/settings_tabs.cpp
  src/hub_data.cpp
  src/hub_pages.cpp
  src/mpv_ipc.cpp
  src/jellyfin.cpp
  src/jellyfin_app.cpp
  src/packages.cpp
  src/webhost.cpp
  src/ext_apps.cpp
  src/web_apps.cpp
  src/romm_app.cpp
  src/web_util.cpp
  src/pointer.cpp
  src/updater.cpp
  src/ini.cpp
  src/padmouse.cpp
)
if(APPLE)
  list(APPEND VOS_SOURCES src/webview_mac.mm src/overlay_mac.mm src/tokenstore_mac.cpp)
endif()

add_executable(ZontoVolcano ${VOS_SOURCES})
if(APPLE)
  set_source_files_properties(src/webview_mac.mm src/overlay_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
endif()
target_include_directories(ZontoVolcano PRIVATE src third_party ${LibArchive_INCLUDE_DIRS})
target_compile_definitions(ZontoVolcano PRIVATE
  VOS_VERSION="${PROJECT_VERSION}"
  VOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")

if(MSVC)
  target_compile_options(ZontoVolcano PRIVATE /W3 /utf-8)
else()
  target_compile_options(ZontoVolcano PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

target_link_libraries(ZontoVolcano PRIVATE
  SDL2::SDL2 SDL2_ttf::SDL2_ttf SDL2_image::SDL2_image
  CURL::libcurl ${LibArchive_LIBRARIES})

if(TARGET SDL2::SDL2main AND WIN32)
  target_link_libraries(ZontoVolcano PRIVATE SDL2::SDL2main)
endif()
if(WIN32)
  target_link_libraries(ZontoVolcano PRIVATE ws2_32 bcrypt)
endif()
if(APPLE)
  target_link_libraries(ZontoVolcano PRIVATE
    "-framework Cocoa" "-framework WebKit" "-framework Security" "-framework QuartzCore" "-framework CoreFoundation")
endif()
if(UNIX AND NOT APPLE)
  target_link_libraries(ZontoVolcano PRIVATE pthread)
endif()

# Ship the fonts beside the binary so the build tree is relocatable.
add_custom_command(TARGET ZontoVolcano POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:ZontoVolcano>/assets)

install(TARGETS ZontoVolcano RUNTIME DESTINATION bin)
install(DIRECTORY assets DESTINATION bin)

# ---- tests: ctest --test-dir build ---------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
  add_executable(vos_tests EXCLUDE_FROM_ALL tests/unit_tests.cpp
    src/util.cpp src/sha256.cpp src/http.cpp src/api.cpp src/qr.cpp src/extract.cpp src/hub_data.cpp
    src/prefs.cpp src/sfx.cpp src/cmd.cpp src/netctl.cpp src/sysctl.cpp
    src/ini.cpp src/packages.cpp src/webhost.cpp src/runner.cpp src/web_util.cpp src/pointer.cpp src/updater.cpp src/padmouse.cpp src/chord.cpp src/bridge.cpp src/webview_util.cpp)
  target_include_directories(vos_tests PRIVATE src third_party ${LibArchive_INCLUDE_DIRS})
  target_compile_definitions(vos_tests PRIVATE VOS_VERSION="${PROJECT_VERSION}" VOS_TEST_DIR="${CMAKE_SOURCE_DIR}/tests"
    VOS_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")
  target_link_libraries(vos_tests PRIVATE SDL2::SDL2 CURL::libcurl ${LibArchive_LIBRARIES})
  if(WIN32)
    target_link_libraries(vos_tests PRIVATE ws2_32 bcrypt)
  elseif(UNIX AND NOT APPLE)
    target_link_libraries(vos_tests PRIVATE pthread)
  endif()
  add_test(NAME build_tests COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target vos_tests)
  add_test(NAME unit COMMAND vos_tests)
  set_tests_properties(build_tests PROPERTIES FIXTURES_SETUP built)
  set_tests_properties(unit PROPERTIES FIXTURES_REQUIRED built)
  if(NOT WIN32)
    add_test(NAME layout COMMAND ${CMAKE_SOURCE_DIR}/tools/ui-lint.sh $<TARGET_FILE:ZontoVolcano>)
  endif()
endif()
