# The Qt 6 Widgets front end (MELEE_LAUNCHER_UI=qt). Included from ../CMakeLists.txt.
# Qt 6.4 API only (Ubuntu 24.04 ships 6.4.2). These sources include launcher_core.h and never compat/windows.h, so
# they get none of the core's compile options. Qt is linked dynamically and shipped as separate .so files (LGPLv3).
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Svg Network)
qt_standard_project_setup()
qt_add_executable(melee_launcher main.cpp MainWindow.cpp MainWindow.h SkinCanvas.cpp SkinCanvas.h SkinPaint.h
  Sidebar.cpp FriendsRail.cpp StatusLine.cpp Theme.cpp Theme.h MeleeText.cpp MeleeText.h Dialogs.cpp Dialogs.h pages/GamePage.cpp pages/GamePage.h pages/ReplaysPage.cpp pages/ReplaysPage.h pages/ModsPage.cpp pages/ModsPage.h LobbyPaint.cpp LobbyPaint.h ChatWindows.cpp ChatText.cpp ChatText.h pages/LeaderboardPage.cpp pages/LeaderboardPage.h
    ColorWheel.cpp ColorWheel.h DesktopEntry.cpp DesktopEntry.h EggOverlay.cpp EggOverlay.h PadInput.cpp PadInput.h ScreenshotPages.cpp ScreenshotPages.h ChatWindows.h SwiftChat.cpp SwiftChat.h resources.qrc)
set_target_properties(melee_launcher PROPERTIES AUTORCC ON)
# port/app for its plain headers only (launcher_skin_palette.h, launcher_skin_icons.inc, launcher_beta.h): no compat.
target_include_directories(melee_launcher PRIVATE "${PORT}/app")
target_link_libraries(melee_launcher PRIVATE melee_launcher_core Qt6::Widgets Qt6::Svg Qt6::Network)
