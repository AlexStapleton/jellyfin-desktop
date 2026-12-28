cmake_minimum_required(VERSION 3.10...3.31)

set(CMAKE_AUTOMOC ON)

find_package(Qt6 ${REQUIRED_QT_VERSION} REQUIRED COMPONENTS Test)

set(TEST_INCLUDE_DIRS
  ${CMAKE_SOURCE_DIR}/src
  ${CMAKE_SOURCE_DIR}/src/core
  ${CMAKE_SOURCE_DIR}/src/shared
  ${CMAKE_SOURCE_DIR}/external
  ${CMAKE_SOURCE_DIR}/src/player
)

set(TEST_COMPILE_DEFS
  PREFIX="${CMAKE_INSTALL_PREFIX}"
)

add_executable(test_systemcomponent test_systemcomponent.cpp)
target_link_libraries(test_systemcomponent jmp_core Qt6::Test)
target_include_directories(test_systemcomponent PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_systemcomponent PRIVATE ${TEST_COMPILE_DEFS})
add_test(NAME test_systemcomponent COMMAND test_systemcomponent)

add_executable(test_log test_log.cpp)
target_link_libraries(test_log jmp_core Qt6::Test)
target_include_directories(test_log PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_log PRIVATE ${TEST_COMPILE_DEFS})
add_test(NAME test_log COMMAND test_log)

add_executable(test_settings test_settings.cpp)
target_link_libraries(test_settings jmp_core Qt6::Test)
target_include_directories(test_settings PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_settings PRIVATE ${TEST_COMPILE_DEFS})
add_test(NAME test_settings COMMAND test_settings)

add_executable(test_displaymanager test_displaymanager.cpp)
target_link_libraries(test_displaymanager jmp_core Qt6::Test)
target_include_directories(test_displaymanager PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_displaymanager PRIVATE ${TEST_COMPILE_DEFS})
add_test(NAME test_displaymanager COMMAND test_displaymanager)

add_executable(test_powercomponent test_powercomponent.cpp)
target_link_libraries(test_powercomponent jmp_core Qt6::Test)
target_include_directories(test_powercomponent PRIVATE ${TEST_INCLUDE_DIRS})
add_test(NAME test_powercomponent COMMAND test_powercomponent)

add_executable(test_pagetrust test_pagetrust.cpp)
target_link_libraries(test_pagetrust jmp_core Qt6::Test)
target_include_directories(test_pagetrust PRIVATE ${TEST_INCLUDE_DIRS})
add_test(NAME test_pagetrust COMMAND test_pagetrust)

add_executable(test_cast test_cast.cpp fake_cast_identity.h)
target_link_libraries(test_cast jmp_core Qt6::Test)
target_include_directories(test_cast PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_cast PRIVATE ${TEST_COMPILE_DEFS})
add_test(NAME test_cast COMMAND test_cast)

add_executable(test_updater test_updater.cpp)
target_link_libraries(test_updater jmp_core Qt6::Test)
target_include_directories(test_updater PRIVATE ${TEST_INCLUDE_DIRS})
target_compile_definitions(test_updater PRIVATE ${TEST_COMPILE_DEFS} SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME test_updater COMMAND test_updater)

if(LINUX_DBUS)
  add_executable(test_mpris test_mpris.cpp)
  target_link_libraries(test_mpris jmp_core Qt6::Test)
  target_include_directories(test_mpris PRIVATE ${TEST_INCLUDE_DIRS})
  target_compile_definitions(test_mpris PRIVATE ${TEST_COMPILE_DEFS})
  add_test(NAME test_mpris COMMAND test_mpris)
endif()

# The workaround for PipeWire's stop deadlock, and that the app exports it.
if(PIPEWIRE_FOUND)
  add_executable(test_pipewirestopguard test_pipewirestopguard.cpp
                 ${CMAKE_SOURCE_DIR}/src/player/PipeWireStopGuard.cpp)
  target_include_directories(test_pipewirestopguard SYSTEM PRIVATE ${PIPEWIRE_INCLUDE_DIRS})
  target_link_libraries(test_pipewirestopguard ${PIPEWIRE_LINK_LIBRARIES} ${CMAKE_DL_LIBS} Threads::Threads)
  add_test(NAME test_pipewirestopguard COMMAND test_pipewirestopguard)
  add_test(NAME pipewire_guard_exported
    COMMAND sh -c "\"$1\" -D \"$2\" | grep -q ' T pw_thread_loop_stop$'" sh ${CMAKE_NM} $<TARGET_FILE:${MAIN_TARGET}>)
endif()

# The web-side plugins, with stubbed native and Jellyfin Web objects. Need
# Node.js; skipped when it is missing.
# The Chromecast player (native/desktopCastPlayer.js).
find_program(NODE_EXECUTABLE NAMES node nodejs)
if(NODE_EXECUTABLE)
  add_test(NAME test_cast_player_js
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_cast_player.js
            ${CMAKE_SOURCE_DIR}/native/desktopCastPlayer.js)
  # Media notifications from the page (native/inputPlugin.js).
  add_test(NAME test_input_plugin_js
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_input_plugin.js
            ${CMAKE_SOURCE_DIR}/native/inputPlugin.js)
  # The mpv video player: end of an episode, loading spinner (native/mpvVideoPlayer.js).
  add_test(NAME test_video_player_js
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_video_player.js
            ${CMAKE_SOURCE_DIR}/native/mpvVideoPlayer.js)
  # The device profile's HDR, Dolby Vision and HEVC settings (native/nativeshell.js).
  add_test(NAME test_device_profile_js
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_device_profile.js
            ${CMAKE_SOURCE_DIR}/native/nativeshell.js)
else()
  message(STATUS "node not found; the JavaScript tests are not added")
endif()

# End-to-end smoke test: runs the app under Xvfb against tests/smoke/fake_server.py
# and checks it connects to a saved server inside the app. Needs xvfb-run and
# python3; skipped when either is missing.
if(UNIX AND NOT APPLE)
  find_program(XVFB_RUN xvfb-run)
  find_program(SMOKE_PYTHON3 python3)
  if(XVFB_RUN AND SMOKE_PYTHON3)
    add_test(NAME smoke_connect
      COMMAND ${XVFB_RUN} -a -s "-screen 0 1280x800x24"
              ${CMAKE_CURRENT_SOURCE_DIR}/smoke/connect_smoke.sh $<TARGET_FILE:${MAIN_TARGET}>)
    set_tests_properties(smoke_connect PROPERTIES
      TIMEOUT 420
      LABELS smoke
      ENVIRONMENT "QTWEBENGINE_DISABLE_SANDBOX=1;QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu;LIBGL_ALWAYS_SOFTWARE=1")
  else()
    message(STATUS "xvfb-run or python3 not found; the smoke_connect test is not added")
  endif()
endif()
