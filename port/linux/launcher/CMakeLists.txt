# Melee Unlocked Launcher for Linux (output MeleeUnlocked). Built beside the Source Port by port/linux/full.
#
# melee_launcher_core: the UI-free core (core/launcher_core.h) over the Windows launcher's logic files, compiled with
# the compat force-include. Front ends link it and include only launcher_core.h.
# melee_launcher: the front end. MELEE_LAUNCHER_UI picks it: qt (Qt 6 Widgets, qt/, the default) or imgui (the older
# Dear ImGui launcher on SDL2/OpenGL, kept as a fallback for now). Both are named MeleeUnlocked.
set(PORT "${PROJECT_SOURCE_DIR}/port")
set(COMPAT "${CMAKE_CURRENT_SOURCE_DIR}/../compat")
include("${PORT}/app/disc_rvz.cmake")
set(MELEE_LAUNCHER_UI "qt" CACHE STRING "Linux launcher front end: qt or imgui")
set_property(CACHE MELEE_LAUNCHER_UI PROPERTY STRINGS imgui qt)
file(STRINGS "${PROJECT_SOURCE_DIR}/VERSION" MELEE_LAUNCHER_VERSION LIMIT_COUNT 1)

# ---------------------------------------------------------------------------- core
set(MELEE_LAUNCHER_CORE_COMPAT_SOURCES
  core/launcher_core.cpp core/lobby_core.cpp core/mods_core.cpp core/lang_core.cpp core/links_core.cpp core/lunar_core.cpp
  "${PORT}/app/launcher_melee_assets.cpp" "${PORT}/app/launcher_replay_data.cpp" "${PORT}/app/launcher_lobby_p2p.cpp" "${PORT}/app/launcher_yougame.cpp"
  "${PORT}/runtime/host/updater.cpp" "${COMPAT}/compat.cpp" "${COMPAT}/winhttp_ws.cpp"
  "${PORT}/app/launcher_mod_catalog.cpp" "${PORT}/runtime/host/mod_scan.cpp" "${PORT}/runtime/host/mod_profile.cpp"
  "${PORT}/app/launcher_room.cpp")
# The YouGame lobby's data (players, rooms, queues, the sign-in by code, messages, chat) lives beside its GDI page in
# launcher_yglobby.cpp. Linux compiles that file unchanged with core/win_ui, whose window and drawing calls are
# no-ops that are never reached (the Qt launcher draws the page).
set(MELEE_LAUNCHER_CORE_WIN_UI_SOURCES "${PORT}/app/launcher_yglobby.cpp" core/yglobby_core.cpp core/win_ui/lobby_linux.cpp)
# The Windows launcher's built-in mod catalog, read out of launcher_mods.inl so both launchers carry one list.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mod_catalog_builtin.inc"
  COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/extract_mod_catalog.py" "${PORT}/app/launcher_mods.inl"
          "${CMAKE_CURRENT_BINARY_DIR}/mod_catalog_builtin.inc"
  DEPENDS "${PORT}/app/launcher_mods.inl" "${CMAKE_CURRENT_SOURCE_DIR}/extract_mod_catalog.py" VERBATIM)
add_library(melee_launcher_core STATIC ${MELEE_LAUNCHER_CORE_COMPAT_SOURCES} ${MELEE_LAUNCHER_CORE_WIN_UI_SOURCES}
  "${CMAKE_CURRENT_BINARY_DIR}/mod_catalog_builtin.inc"
  "${PORT}/app/launcher_trace_view.cpp" "${PORT}/runtime/host/net_trace_read.cpp"
  "${PORT}/app/launcher_yougame_app.cpp" "${PORT}/runtime/hle/yougame_channel.cpp" "${PORT}/third_party/dht/dht.c"
  core/pad_core.cpp)
if(APPLE)
  target_sources(melee_launcher_core PRIVATE core/mac_platform.mm core/mac_game_bridge.cpp)
  set_source_files_properties(core/mac_platform.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(melee_launcher_core PUBLIC "-framework Foundation" "-framework Security" iconv)
  # The Mac launcher's own version: the game's VERSION plus port/mac/launcher/MAC_REVISION for Mac-only fixes
  # (1.0.89.1). Its updater compares against it; the rest of the launcher keeps the game's version.
  file(STRINGS "${PORT}/mac/launcher/MAC_REVISION" MELEE_MAC_REVISION LIMIT_COUNT 1)
  set(MELEE_MAC_LAUNCHER_VERSION "${MELEE_LAUNCHER_VERSION}")
  if(MELEE_MAC_REVISION AND NOT MELEE_MAC_REVISION STREQUAL "0")
    set(MELEE_MAC_LAUNCHER_VERSION "${MELEE_LAUNCHER_VERSION}.${MELEE_MAC_REVISION}")
  endif()
  target_compile_definitions(melee_launcher_core PRIVATE MELEE_MAC_LAUNCHER_VERSION="${MELEE_MAC_LAUNCHER_VERSION}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PORT}/mac/launcher/MAC_REVISION")
endif()
# Only the core and the shared logic see compat/windows.h: its Win32 names would collide with Qt's headers.
set_source_files_properties(${MELEE_LAUNCHER_CORE_COMPAT_SOURCES}
  PROPERTIES COMPILE_OPTIONS "-include;${COMPAT}/windows.h;-Wno-unknown-pragmas")
set_source_files_properties(${MELEE_LAUNCHER_CORE_WIN_UI_SOURCES} PROPERTIES COMPILE_OPTIONS
  "-include;${COMPAT}/windows.h;-include;${CMAKE_CURRENT_SOURCE_DIR}/core/win_ui/win_ui.h;-I${CMAKE_CURRENT_SOURCE_DIR}/core/win_ui;-Wno-unknown-pragmas")
target_include_directories(melee_launcher_core
  # port/app and runtime/host: launcher_core.h includes their plain replay and trace headers (never compat).
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core" "${PORT}/app" "${PORT}/runtime/host"
  PRIVATE "${COMPAT}" "${CMAKE_CURRENT_BINARY_DIR}" "${PORT}/linux" "${PORT}/runtime/abi" "${PORT}/runtime/hle" "${PORT}/runtime/ppc" "${PORT}/runtime/gx"
          "${PORT}/third_party" "${PORT}/third_party/dht" "${PORT}/third_party/monocypher")
target_compile_features(melee_launcher_core PUBLIC cxx_std_17)
target_compile_definitions(melee_launcher_core PUBLIC MELEE_LINUX PRIVATE MELEE_PORT_VERSION="${MELEE_LAUNCHER_VERSION}")
# SDL2: compat.cpp (shared with the game) uses it for the clipboard and the screensaver, guarded by SDL_WasInit.
target_link_libraries(melee_launcher_core PUBLIC port_disc_rvz full_monocypher SDL2::SDL2 CURL::libcurl OpenSSL::Crypto
  Threads::Threads ${CMAKE_DL_LIBS})
# libusb: the official GameCube adapter for controller navigation (core/pad_core.cpp, through the game's own
# port/linux/gc_adapter.cpp). Optional: without it the launcher reads controllers through SDL2 only.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT TARGET PkgConfig::LIBUSB)
  pkg_check_modules(LIBUSB QUIET IMPORTED_TARGET libusb-1.0)
endif()
if(TARGET PkgConfig::LIBUSB)
  target_sources(melee_launcher_core PRIVATE "${PORT}/linux/gc_adapter.cpp")
  target_compile_definitions(melee_launcher_core PRIVATE MELEE_LAUNCHER_GC_ADAPTER=1)
  target_link_libraries(melee_launcher_core PUBLIC PkgConfig::LIBUSB)
else()
  message(STATUS "libusb-1.0 not found: the launcher reads controllers through SDL2 only (no GameCube adapter)")
endif()

# ---------------------------------------------------------------------------- front end
if(MELEE_LAUNCHER_UI STREQUAL "imgui")
  add_executable(melee_launcher imgui/launcher_imgui.cpp)
  # Plain headers only (constants): launcher_beta.h, launcher_stage_builder.h. No compat force-include here.
  target_include_directories(melee_launcher PRIVATE imgui "${PORT}/app")
  target_link_libraries(melee_launcher PRIVATE melee_launcher_core full_imgui SDL2::SDL2 OpenGL::GL GLEW::GLEW)
elseif(MELEE_LAUNCHER_UI STREQUAL "qt")
  add_subdirectory(qt)   # qt/CMakeLists.txt: Qt 6 Widgets, linking melee_launcher_core
else()
  message(FATAL_ERROR "MELEE_LAUNCHER_UI must be imgui or qt, not '${MELEE_LAUNCHER_UI}'.")
endif()
# Both front ends land at <build>/launcher/MeleeUnlocked, where tools/package_linux_release.py looks.
set_target_properties(melee_launcher PROPERTIES OUTPUT_NAME MeleeUnlocked RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
if(APPLE)
  # port/mac/launcher: a .app bundle; package-launcher.sh puts the libraries in Contents/Frameworks.
  set_target_properties(melee_launcher PROPERTIES MACOSX_BUNDLE ON OUTPUT_NAME "Melee Unlocked"
    MACOSX_BUNDLE_GUI_IDENTIFIER space.towenaar.melee-unlocked-launcher
    MACOSX_BUNDLE_BUNDLE_NAME "Melee Unlocked" MACOSX_BUNDLE_SHORT_VERSION_STRING "${MELEE_LAUNCHER_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${MELEE_MAC_LAUNCHER_VERSION}")
  target_link_options(melee_launcher PRIVATE "-Wl,-rpath,@executable_path/../Frameworks")
else()
  target_link_options(melee_launcher PRIVATE "-Wl,-rpath,\$ORIGIN/lib" -Wl,--enable-new-dtags)
endif()

# ---------------------------------------------------------------------------- tests
add_test(NAME linux_launcher_quick_play
  COMMAND "${Python3_EXECUTABLE}" "${PORT}/tests/linux_launcher_quick_play_test.py" $<TARGET_FILE:melee_launcher>)
add_executable(linux_launcher_room_directory_test "${PORT}/tests/launcher_room_directory_test.cpp")
target_include_directories(linux_launcher_room_directory_test PRIVATE "${PORT}/third_party")
target_compile_features(linux_launcher_room_directory_test PRIVATE cxx_std_17)
target_compile_options(linux_launcher_room_directory_test PRIVATE -UNDEBUG)
add_test(NAME linux_launcher_room_directory COMMAND linux_launcher_room_directory_test)
add_executable(linux_launcher_watch_directory_test "${PORT}/tests/launcher_watch_directory_test.cpp")
target_include_directories(linux_launcher_watch_directory_test PRIVATE "${PORT}/app" "${PORT}/third_party")
target_compile_features(linux_launcher_watch_directory_test PRIVATE cxx_std_17)
target_compile_options(linux_launcher_watch_directory_test PRIVATE -UNDEBUG)
add_test(NAME linux_launcher_watch_directory COMMAND linux_launcher_watch_directory_test)
# The core alone, as a Qt front end sees it: launcher.ini round trip, the disc check, replay filtering, mod lookup.
add_executable(linux_launcher_core_test "${PORT}/tests/linux_launcher_core_test.cpp")
target_link_libraries(linux_launcher_core_test PRIVATE melee_launcher_core)
target_compile_options(linux_launcher_core_test PRIVATE -UNDEBUG)
add_test(NAME linux_launcher_core COMMAND linux_launcher_core_test)
# Lunar Melee uploads (port/app/lunar_upload.h), the same test as Windows' port_lunar_upload_test.
add_executable(linux_lunar_upload_test "${PORT}/tests/lunar_upload_test.cpp")
target_include_directories(linux_lunar_upload_test PRIVATE "${PORT}/app" "${PORT}/third_party")
target_compile_features(linux_lunar_upload_test PRIVATE cxx_std_17)
target_compile_options(linux_lunar_upload_test PRIVATE -UNDEBUG)
target_link_libraries(linux_lunar_upload_test PRIVATE Threads::Threads)
add_test(NAME linux_lunar_upload COMMAND linux_lunar_upload_test)
# The Brawl Online palette the Qt launcher draws with, held to the Windows values.
add_executable(launcher_skin_palette_test "${PORT}/tests/launcher_skin_palette_test.cpp")
target_include_directories(launcher_skin_palette_test PRIVATE "${PORT}/app")
target_compile_features(launcher_skin_palette_test PRIVATE cxx_std_17)
add_test(NAME linux_launcher_skin_palette COMMAND launcher_skin_palette_test)

# The updater's Linux half (the release .tar.gz's checks and unpack, update.sh on install folders made here), and
# the launcher's whole update against a stand-in release on 127.0.0.1.
add_executable(linux_updater_test "${PORT}/tests/updater_linux_test.cpp" "${PORT}/runtime/host/updater.cpp"
  "${COMPAT}/compat.cpp" "${COMPAT}/winhttp_ws.cpp")
target_include_directories(linux_updater_test PRIVATE "${COMPAT}" "${PORT}/runtime/host" "${PORT}/runtime/hle" "${PORT}/runtime/ppc"
  "${PORT}/runtime/gx" "${PORT}/third_party")
target_compile_features(linux_updater_test PRIVATE cxx_std_17)
target_compile_definitions(linux_updater_test PRIVATE MELEE_LINUX)
set_source_files_properties("${PORT}/tests/updater_linux_test.cpp" PROPERTIES COMPILE_OPTIONS "-include;${COMPAT}/windows.h;-Wno-unknown-pragmas")
target_link_libraries(linux_updater_test PRIVATE SDL2::SDL2 CURL::libcurl OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME linux_updater COMMAND linux_updater_test)
add_test(NAME linux_launcher_update
  COMMAND "${Python3_EXECUTABLE}" "${PORT}/tests/linux_launcher_update_test.py" $<TARGET_FILE:melee_launcher>)
set_tests_properties(linux_launcher_update PROPERTIES TIMEOUT 300)
# The Qt launcher's offscreen smoke test: every page at scale 1 and 2, with the preview lobby, and signed in by code
# against the YouGame stand-in (tools/yougame_fake/fake_site.py on 127.0.0.1; never the real service).
if(MELEE_LAUNCHER_UI STREQUAL "qt")
  add_test(NAME linux_launcher_pages
    COMMAND "${Python3_EXECUTABLE}" "${PORT}/tests/linux_launcher_pages_test.py" $<TARGET_FILE:melee_launcher>)
  add_test(NAME linux_launcher_pages_yougame
    COMMAND "${Python3_EXECUTABLE}" "${PORT}/tests/linux_launcher_pages_test.py" $<TARGET_FILE:melee_launcher>
            --yougame "${PROJECT_SOURCE_DIR}/tools/yougame_fake/fake_site.py")
  set_tests_properties(linux_launcher_pages linux_launcher_pages_yougame PROPERTIES TIMEOUT 180)
endif()
