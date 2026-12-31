cmake_minimum_required(VERSION 3.22)
project(axeTerm VERSION 0.1.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Sql ShaderTools)
if(NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()
qt_standard_project_setup(REQUIRES 6.8)

# Ghostty's terminal core. Point GHOSTTY_VT_PREFIX at an installed copy, or let
# scripts/build-core.sh build the pinned revision (needs Zig).
set(core_prefix "${CMAKE_SOURCE_DIR}/deps/ghostty-vt")
if(NOT EXISTS "${core_prefix}")
    set(core_prefix "${CMAKE_SOURCE_DIR}/../deps/ghostty-vt")
endif()
set(GHOSTTY_VT_PREFIX "${core_prefix}" CACHE PATH "Prefix with lib/libghostty-vt.a")
find_library(GHOSTTY_VT_LIB NAMES libghostty-vt.a PATHS "${GHOSTTY_VT_PREFIX}/lib" NO_DEFAULT_PATH)
find_path(GHOSTTY_VT_INCLUDE ghostty/vt.h PATHS "${GHOSTTY_VT_PREFIX}/include" NO_DEFAULT_PATH)
if(NOT GHOSTTY_VT_LIB OR NOT GHOSTTY_VT_INCLUDE)
    message(FATAL_ERROR "libghostty-vt not found in ${GHOSTTY_VT_PREFIX}. Run scripts/build-core.sh first.")
endif()

# Everything but main(), shared by the application and its tests.
qt_add_library(axetermcore OBJECT
    src/access.cpp src/agent.cpp src/agent.h src/ai.cpp src/ai.h src/api.cpp src/api.h
    src/app.cpp src/app.h src/config.cpp src/config.h src/fonts.cpp src/fonts.h src/bidi.cpp src/bidi.h src/blur.cpp src/blur.h src/glyphs.cpp src/glyphs.h
    src/extras.cpp src/kwin.cpp src/kwin.h src/keep.h src/keepsake.cpp src/session.cpp src/session.h src/platform.cpp src/platform.h src/shellpty.cpp src/shellpty.h src/unit.cpp src/unit.h
    src/tmux.cpp src/tmux.h src/updates.cpp src/watch.cpp src/watch.h src/writer.cpp src/writer.h
    src/terminalview.h src/terminalrender.cpp src/terminalsession.cpp src/terminalinput.cpp)
target_include_directories(axetermcore PUBLIC src "${GHOSTTY_VT_INCLUDE}" PRIVATE "${CMAKE_BINARY_DIR}/generated")
# What this is built from, and where, for "Check for updates". Only the files that use it are compiled again when it changes.
set(commit "")
set(changed false)
if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND git status --porcelain --untracked-files=no WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE changes ERROR_QUIET)
    if(NOT "${changes}" STREQUAL "")
        set(changed true)
    endif()
endif()
option(AXETERM_RELEASE "For people to download: it looks for newer releases, and not for newer changes" OFF)
if(AXETERM_RELEASE)
    set(release true)
    set(source "") # it is updated by downloading the next one, and where it was built is nobody's business
    set(build "")
else()
    set(release false)
    set(source "${CMAKE_SOURCE_DIR}")
    set(build "${CMAKE_BINARY_DIR}")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/generated/built.h" CONTENT "#pragma once\n#define AXETERM_RELEASE @release@\n#define AXETERM_COMMIT \"@commit@\"\n#define AXETERM_CHANGED @changed@\n#define AXETERM_SOURCE \"@source@\"\n#define AXETERM_BUILD \"@build@\"\n" @ONLY)
target_compile_definitions(axetermcore PUBLIC AXETERM_VERSION="${PROJECT_VERSION}" GHOSTTY_STATIC)
target_compile_options(axetermcore PRIVATE -Wall -Wextra)
# The Qt headers are most of what there is to compile.
target_precompile_headers(axetermcore PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:<QtCore/QtCore$<ANGLE-R>>" "$<$<COMPILE_LANGUAGE:CXX>:<QtQuick/QtQuick$<ANGLE-R>>" "$<$<COMPILE_LANGUAGE:CXX>:<QtNetwork/QLocalServer$<ANGLE-R>>")
target_link_libraries(axetermcore PUBLIC Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Sql "${GHOSTTY_VT_LIB}")
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    target_sources(axetermcore PRIVATE src/macmenu.h src/macmenu.mm)
    set_source_files_properties(src/macmenu.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc" SKIP_PRECOMPILE_HEADERS ON SKIP_AUTOMOC ON)
    target_link_libraries(axetermcore PUBLIC "-framework AppKit" "-framework Carbon")
else()
    target_link_libraries(axetermcore PUBLIC util Qt6::DBus)
endif()

find_package(LayerShellQt QUIET) # the drop-down window on Wayland
if(LayerShellQt_FOUND)
    target_link_libraries(axetermcore PUBLIC LayerShellQt::Interface)
    target_compile_definitions(axetermcore PRIVATE AXETERM_LAYER_SHELL)
endif()

if(NOT APPLE) # blur behind see-through windows on Wayland
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    find_program(WAYLAND_SCANNER wayland-scanner)
    if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER)
        set(effect "${CMAKE_SOURCE_DIR}/protocols/ext-background-effect-v1.xml")
        set(effect_dir "${CMAKE_BINARY_DIR}/protocols")
        file(MAKE_DIRECTORY "${effect_dir}")
        add_custom_command(OUTPUT "${effect_dir}/ext-background-effect-v1.h" "${effect_dir}/ext-background-effect-v1.c"
            COMMAND "${WAYLAND_SCANNER}" client-header "${effect}" "${effect_dir}/ext-background-effect-v1.h"
            COMMAND "${WAYLAND_SCANNER}" private-code "${effect}" "${effect_dir}/ext-background-effect-v1.c"
            DEPENDS "${effect}" VERBATIM)
        target_sources(axetermcore PRIVATE "${effect_dir}/ext-background-effect-v1.h" "${effect_dir}/ext-background-effect-v1.c")
        target_include_directories(axetermcore PRIVATE "${effect_dir}")
        target_link_libraries(axetermcore PUBLIC PkgConfig::WAYLAND_CLIENT)
        target_compile_definitions(axetermcore PRIVATE AXETERM_BLUR)
    endif()
endif()

qt_add_shaders(axetermcore shaders PREFIX "/axeterm" GLSL "300es,330" HLSL 50 MSL 12 FILES
    shaders/cells.vert shaders/cells.frag shaders/screen.vert shaders/screen.frag shaders/half.frag shaders/glow.frag shaders/persist.frag shaders/veil.frag)

file(GLOB ui RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS ui/*.qml)
qt_add_resources(axetermcore ui PREFIX "/axeterm" FILES ${ui})

qt_add_resources(axetermcore noise PREFIX "/axeterm" BASE resources FILES resources/noise.png)

set(font_dir resources/fonts)
set(fonts
    ${font_dir}/jetbrains-mono/JetBrainsMonoNerdFontMono-Regular.ttf
    ${font_dir}/jetbrains-mono/JetBrainsMonoNerdFontMono-Bold.ttf
    ${font_dir}/jetbrains-mono/JetBrainsMonoNerdFontMono-Italic.ttf
    ${font_dir}/jetbrains-mono/JetBrainsMonoNerdFontMono-BoldItalic.ttf
    ${font_dir}/iosevka/IosevkaTermNerdFontMono-Regular.ttf
    ${font_dir}/fira-code/FiraCodeNerdFontMono-Regular.ttf
    ${font_dir}/hack/HackNerdFontMono-Regular.ttf
    ${font_dir}/ibm-3278/3270NerdFontMono-Regular.ttf
    ${font_dir}/source-code-pro/SauceCodeProNerdFontMono-Regular.ttf
    ${font_dir}/opendyslexic/OpenDyslexicMNerdFontMono-Regular.otf
    # pixel fonts
    ${font_dir}/terminus/TerminessNerdFontMono-Regular.ttf
    ${font_dir}/bigblue-terminal/BigBlueTerm437NerdFontMono-Regular.ttf
    ${font_dir}/departure-mono/DepartureMonoNerdFontMono-Regular.otf
    ${font_dir}/gohu/GohuFont11NerdFontMono-Regular.ttf
    ${font_dir}/cozette/CozetteVector.ttf
    ${font_dir}/fixedsys-excelsior/FSEX301-L2.ttf
    ${font_dir}/greybeard/Greybeard-16px.ttf
    ${font_dir}/unscii/unscii-8.ttf
    ${font_dir}/unscii/unscii-8-thin.ttf
    ${font_dir}/unscii/unscii-16-full.ttf
    ${font_dir}/apple2/PrintChar21.ttf
    ${font_dir}/atari-400-800/AtariClassic-Regular.ttf
    ${font_dir}/pet-me/PetMe.ttf
    ${font_dir}/pet-me/PetMe64.ttf
    ${font_dir}/oldschool-pc-fonts/PxPlus_IBM_EGA_8x8.ttf
    ${font_dir}/oldschool-pc-fonts/PxPlus_IBM_VGA_8x16.ttf)
set(pack "${CMAKE_BINARY_DIR}/fonts.rcc") # see src/fontpack.cpp
set(packed "")
set(list "<RCC><qresource prefix=\"/axeterm/fonts\">\n")
foreach(f ${fonts})
    get_filename_component(n ${f} NAME)
    string(APPEND list "<file alias=\"${n}\">${CMAKE_SOURCE_DIR}/${f}</file>\n")
    list(APPEND packed "${CMAKE_SOURCE_DIR}/${f}")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/fonts.qrc" CONTENT "${list}</qresource></RCC>\n" @ONLY)
add_custom_command(OUTPUT "${pack}" COMMAND Qt6::rcc --binary "${CMAKE_BINARY_DIR}/fonts.qrc" -o "${pack}" DEPENDS "${CMAKE_BINARY_DIR}/fonts.qrc" ${packed} VERBATIM)
target_sources(axetermcore PRIVATE src/fontpack.cpp "${pack}")
set_source_files_properties(src/fontpack.cpp PROPERTIES OBJECT_DEPENDS "${pack}" COMPILE_DEFINITIONS "FONT_PACK=\"${pack}\"" SKIP_PRECOMPILE_HEADERS ON)

file(GLOB themes RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS resources/themes/*)
file(GLOB_RECURSE shell RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS resources/shell-integration/* resources/claude/* resources/python/*.py)
set(icons "") # drawn by scripts/draw-icon.py
foreach(size 16 24 32 48 64 96 128 256)
    list(APPEND icons resources/icons/${size}.png)
endforeach()
qt_add_resources(axetermcore data PREFIX "/axeterm" BASE resources FILES resources/config.default ${icons} ${themes} ${shell})

qt_add_executable(axeterm src/main.cpp)
if(APPLE)
    target_sources(axeterm PRIVATE resources/axeterm.icns)
    set_source_files_properties(resources/axeterm.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
target_link_libraries(axeterm PRIVATE axetermcore)
# Runs for every step an agent takes, so it is kept apart from Qt.
file(READ resources/remote.sh remote)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS resources/remote.sh)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/generated/remote.h" CONTENT "static const char kRemote[] = R\"axe(@remote@)axe\";\n" @ONLY)
add_executable(axectl src/axectl.cpp)
target_include_directories(axectl PRIVATE "${CMAKE_BINARY_DIR}/generated")
qt_add_executable(axeterm-mcp src/mcp.cpp)
target_link_libraries(axeterm-mcp PRIVATE Qt6::Core Qt6::Network)
target_compile_definitions(axeterm-mcp PRIVATE AXETERM_VERSION="${PROJECT_VERSION}")
set_target_properties(axeterm-mcp PROPERTIES MACOSX_BUNDLE OFF)
set_target_properties(axectl PROPERTIES AUTOMOC OFF MACOSX_BUNDLE OFF)

set(AXETERM_LEAST_MACOS 13.0) # for Info.plist: what Qt itself needs, or what this is built for
if(CMAKE_OSX_DEPLOYMENT_TARGET)
    set(AXETERM_LEAST_MACOS ${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
set_target_properties(axeterm PROPERTIES
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/resources/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.masterunix.axeterm
    MACOSX_BUNDLE_BUNDLE_NAME axeTerm
    MACOSX_BUNDLE_ICON_FILE axeterm.icns
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})

include(GNUInstallDirs)
install(TARGETS axeterm BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(APPLE)
    install(TARGETS axectl axeterm-mcp RUNTIME DESTINATION axeterm.app/Contents/MacOS)
else()
    install(TARGETS axectl axeterm-mcp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
if(NOT APPLE)
    install(FILES resources/axeterm.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    set(shared_folders "") # those of others that the icons are put into
    foreach(size 16 24 32 48 64 96 128 256 512)
        install(FILES resources/icons/${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps RENAME axeterm.png)
        list(APPEND shared_folders /usr/share/icons/hicolor/${size}x${size} /usr/share/icons/hicolor/${size}x${size}/apps)
    endforeach()
    install(FILES resources/io.github.masterunix.axeterm.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/axeterm)
    install(FILES resources/fonts/README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/axeterm RENAME FONTS.md)
    # Packages for Debian and Fedora, see packaging/linux/build.sh
    set(CPACK_PACKAGE_NAME axeterm)
    set(CPACK_PACKAGE_VENDOR "axeTerm")
    set(CPACK_PACKAGE_CONTACT "axeTerm <https://github.com/masterunix/axeTerm>")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/masterunix/axeTerm")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "A fast terminal with the glow of an old screen, made for working with AI agents")
    set(CPACK_PACKAGE_DESCRIPTION "axeTerm shows in every tab what goes on in it: which agent is working, which one waits for you, which command failed. It has tabs on any edge, splits, floating panes, search across all windows, instant replay, and windows that come back with what was running in them. Its looks go from amber to e-ink, and every effect can be tuned or switched off.")
    set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
    set(CPACK_STRIP_FILES ON)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SECTION x11)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qml6-module-qtquick, qml6-module-qtquick-window, qml6-module-qtquick-controls, qml6-module-qtquick-templates, qml6-module-qtquick-dialogs, qml6-module-qtquick-effects, qml6-module-qtquick-layouts, qml6-module-qtqml-workerscript, qml6-module-qt-labs-folderlistmodel, qt6-wayland")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qml6-module-qtwebengine, libsecret-tools, git")
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtdeclarative")
    set(CPACK_RPM_PACKAGE_SUGGESTS "qt6-qtwebengine, libsecret, git")
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/applications /usr/share/icons /usr/share/icons/hicolor ${shared_folders} /usr/share/metainfo /usr/share/licenses)
    include(CPack)
endif()

option(AXETERM_TESTS "Build the tests" ON)
if(AXETERM_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    foreach(name terminal ui)
        qt_add_executable(test_${name} tests/test_${name}.cpp)
        target_link_libraries(test_${name} PRIVATE axetermcore Qt6::Test)
        target_compile_definitions(test_${name} PRIVATE AXECTL="$<TARGET_FILE:axectl>" AXEMCP="$<TARGET_FILE:axeterm-mcp>")
        add_dependencies(test_${name} axectl axeterm-mcp)
        target_compile_options(test_${name} PRIVATE -O0) # what is tested is optimized, the tests need not be
        set(parts 3)
        if("${name}" STREQUAL "ui") # these take the longest. In quotes: "ui" is also the list of files above
            set(parts 6)
        endif()
        math(EXPR last "${parts} - 1")
        foreach(part RANGE ${last})
            add_test(NAME ${name}-${part} COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/part.sh $<TARGET_FILE:test_${name}> ${part} ${parts})
            # The null backend runs the full scene graph without needing a GPU.
            set_tests_properties(${name}-${part} PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null;QT_FORCE_STDERR_LOGGING=1")
        endforeach()
    endforeach()
    if(APPLE)
        qt_add_executable(test_macmenu tests/test_macmenu.mm)
        target_link_libraries(test_macmenu PRIVATE axetermcore Qt6::Test Qt6::QuickControls2)
        target_compile_options(test_macmenu PRIVATE -O0 -fobjc-arc)
        set_target_properties(test_macmenu PROPERTIES MACOSX_BUNDLE OFF)
        add_test(NAME macmenu COMMAND test_macmenu)
        set_tests_properties(macmenu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME selfupdate COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/selfupdate.sh)
        set_tests_properties(selfupdate PROPERTIES TIMEOUT 60)
        add_test(NAME client COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/client.py)
        set_tests_properties(client PROPERTIES TIMEOUT 60)
    endif()
    if(Python3_FOUND AND CMAKE_SYSTEM_NAME STREQUAL "Linux") # reads /proc
        add_library(slowdisk SHARED tests/slowdisk.c)
        target_link_libraries(slowdisk PRIVATE ${CMAKE_DL_LIBS})
        foreach(how quitting withoutWindow withoutScreen quietChanges zoomedAway jobsAreKnown tmuxGoesOn tmuxEndedMeanwhile agreementsHold fullScreenIsOver wildNumbers commandGoesOn picturesComeBack inTheMiddle signsStay noRoomForThreads crashing crashingAtOnce backAtOnce terminating restarting renewing inAService nextOneFails noGapBetween onHyprland addresses agentsEverywhere listedEverywhere foundEverywhere allInOne gatheredHalfway addressesGo killedInBetween tabsChangeHands programsInTabs openedForAProgram sameNumbers several leaving dropDownFirst dropDownLast rightOneAnswers withoutText screens fewLines switchedOn twoCrashes quickRestart longPaths keeperGone keeperIsSlow fewerLines programTwice programAgain staysAsSet folded arranged outputEnds goesOnWithoutText picturesAgain halfTheWayIn arrangedAll arrangedPatiently arrangedInOrder arrangedWhoever arrangedFromOutside switchedOff programs scripts atOnce fullDisk slowDisk startsLight elevenWindows writeRetry damaged wrongDoor nowhere reconnecting)
            add_test(NAME restore-${how} COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/restore.py ${CMAKE_BINARY_DIR} ${how})
            set_tests_properties(restore-${how} PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
        endforeach()
        add_test(NAME kde COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/kde.py ${CMAKE_BINARY_DIR})
        set_tests_properties(kde PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # What only goes wrong when something is really drawn. Mesa draws without a GPU as well.
        set(draw ${CMAKE_CURRENT_SOURCE_DIR}/tests/draw.sh $<TARGET_FILE:test_ui>)
        add_test(NAME drawing COMMAND ${draw} controlsLeaveNoAfterglow afterglowKeepsItsColor webPagesKeepTheirColors linkColorOnScreen overviewShowsHiddenTabs afterglowSurvivesResizing)
        # The same resizing with an allocator that notices writes to freed memory.
        add_library(guard SHARED tests/guard.c)
        target_link_libraries(guard PRIVATE ${CMAKE_DL_LIBS})
        target_compile_options(guard PRIVATE -O1 -fno-builtin) # or the compiler sees through it
        add_test(NAME memory COMMAND ${draw} afterglowSurvivesResizing panesMoveWithTheirProgram replayShowsThePast tabsHide panesFloat wholeTabsMove)
        add_test(NAME memory-selftest COMMAND ${draw} afterglowSurvivesResizing)
        set_tests_properties(drawing memory memory-selftest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
        set_tests_properties(memory PROPERTIES ENVIRONMENT "GUARD=$<TARGET_FILE:guard>")
        set_tests_properties(memory-selftest PROPERTIES WILL_FAIL TRUE ENVIRONMENT "GUARD=$<TARGET_FILE:guard>;GUARD_SELFTEST=1")
    endif()
endif()
