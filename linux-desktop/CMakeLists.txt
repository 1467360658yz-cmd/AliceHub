cmake_minimum_required(VERSION 3.22)
project(alicehub-linux VERSION 0.2.0 LANGUAGES C CXX)

# C++23: <stdatomic.h> then maps the C core's atomic_bool onto std::atomic<bool>.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)

option(ALICEHUB_DESKTOP_TESTS "Build QtTest suites" ON)

get_filename_component(ALICEHUB_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ALICEHUB_GIT_COMMIT "" CACHE STRING "Git commit SHA embedded for update checks")
set(_alicehub_git_commit "${ALICEHUB_GIT_COMMIT}")
string(STRIP "${_alicehub_git_commit}" _alicehub_git_commit)
if(NOT _alicehub_git_commit AND DEFINED ENV{ALICEHUB_GIT_COMMIT})
    string(STRIP "$ENV{ALICEHUB_GIT_COMMIT}" _alicehub_git_commit)
endif()
set(ALICEHUB_GIT_EPOCH 0)
if(NOT _alicehub_git_commit)
    foreach(_commit_file "${CMAKE_CURRENT_SOURCE_DIR}/GIT_COMMIT" "${ALICEHUB_REPO_ROOT}/GIT_COMMIT")
        if(EXISTS "${_commit_file}")
            file(READ "${_commit_file}" _file_commit)
            string(STRIP "${_file_commit}" _file_commit)
            if(_file_commit)
                set(_alicehub_git_commit "${_file_commit}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_commit_file}")
                break()
            endif()
        endif()
    endforeach()
endif()
if(NOT _alicehub_git_commit)
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD WORKING_DIRECTORY "${ALICEHUB_REPO_ROOT}"
                        OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
        if(_rc EQUAL 0 AND _commit)
            set(_alicehub_git_commit "${_commit}")
            execute_process(COMMAND "${GIT_EXECUTABLE}" log -1 --format=%ct WORKING_DIRECTORY "${ALICEHUB_REPO_ROOT}"
                            OUTPUT_VARIABLE _epoch OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _epoch_rc)
            if(_epoch_rc EQUAL 0 AND _epoch MATCHES "^[0-9]+$")
                set(ALICEHUB_GIT_EPOCH "${_epoch}")
            endif()
        endif()
    endif()
endif()
if(NOT _alicehub_git_commit)
    set(_alicehub_git_commit "unknown")
endif()
set(ALICEHUB_GIT_COMMIT "${_alicehub_git_commit}")

# Shared C core (unmodified upstream sources under cmake/switch/hub, libsys4, xsystem4 save codec).
add_subdirectory(core)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Qml Quick QuickControls2)
find_package(KF6Kirigami REQUIRED)
find_package(KF6I18n 6.8 REQUIRED)
find_package(KF6CoreAddons REQUIRED)
find_package(KF6StatusNotifierItem QUIET)
find_package(KF6Notifications QUIET)
find_package(Qt6Keychain QUIET)
find_package(KF6GlobalAccel QUIET)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

qt_standard_project_setup(REQUIRES 6.5)

# ---- built-in cover art: upstream icons + alias index from generate_artwork.py ----
set(ARTWORK_DIR "${ALICEHUB_REPO_ROOT}/project/app/src/main/res/drawable-nodpi")
set(ARTWORK_INDEX "${CMAKE_CURRENT_BINARY_DIR}/artwork/index.json")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_artwork_index.py"
                        "${ALICEHUB_REPO_ROOT}" "${ARTWORK_INDEX}"
                RESULT_VARIABLE _art_rc OUTPUT_VARIABLE _art_out ERROR_VARIABLE _art_err)
if(NOT _art_rc EQUAL 0)
    message(FATAL_ERROR "artwork index generation failed: ${_art_err}")
endif()
message(STATUS "${_art_out}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${ALICEHUB_REPO_ROOT}/cmake/switch/generate_artwork.py" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_artwork_index.py")
file(GLOB ARTWORK_FILES "${ARTWORK_DIR}/ic_game_*.webp" "${ARTWORK_DIR}/ic_game_*.png")
foreach(f IN LISTS ARTWORK_FILES)
    get_filename_component(_n "${f}" NAME)
    string(REGEX REPLACE "^ic_game_" "" _n "${_n}")
    set_source_files_properties("${f}" PROPERTIES QT_RESOURCE_ALIAS "${_n}")
endforeach()
set_source_files_properties("${ARTWORK_INDEX}" PROPERTIES QT_RESOURCE_ALIAS "index.json")

# ---- application logic (also linked by the tests) ----
add_library(alicehub_desktop_app STATIC
    src/async.h
    src/corebridge.cpp src/corebridge.h
    src/launchplan.cpp src/launchplan.h
    src/covers.cpp src/covers.h
    src/paths.cpp src/paths.h
    src/appsettings.cpp src/appsettings.h
    src/gamelibrary.cpp src/gamelibrary.h
    src/controllers.cpp src/controllers.h
    src/secretstore.cpp src/secretstore.h
    src/enginelauncher.cpp src/enginelauncher.h
    src/runtimecontrol.cpp src/runtimecontrol.h
    src/translation.cpp src/translation.h
    src/audioprobe.cpp src/audioprobe.h
    src/gamefeatures.cpp src/gamefeatures.h
)
target_include_directories(alicehub_desktop_app PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(alicehub_desktop_app PUBLIC alicehub_desktop_core Qt6::Core Qt6::Gui Qt6::Network)
target_compile_definitions(alicehub_desktop_app PRIVATE
    ALICEHUB_GIT_COMMIT_STR="${ALICEHUB_GIT_COMMIT}" ALICEHUB_GIT_EPOCH=${ALICEHUB_GIT_EPOCH})
if(KF6GlobalAccel_FOUND)
    target_compile_definitions(alicehub_desktop_app PRIVATE HAVE_KGLOBALACCEL)
    target_link_libraries(alicehub_desktop_app PUBLIC KF6::GlobalAccel)
    message(STATUS "Global shortcuts: KGlobalAccel")
else()
    message(STATUS "KF6GlobalAccel not found: the privacy shortcut works inside the window only")
endif()
if(Qt6Keychain_FOUND)
    target_compile_definitions(alicehub_desktop_app PRIVATE HAVE_QTKEYCHAIN)
    target_link_libraries(alicehub_desktop_app PUBLIC qt6keychain)
    message(STATUS "Secret Service: QtKeychain")
else()
    message(WARNING "Qt6Keychain not found: WebDAV passwords are kept for the session only")
endif()
set_source_files_properties("${ALICEHUB_REPO_ROOT}/docs/online-download-terms.md" PROPERTIES QT_RESOURCE_ALIAS "online-download-terms.md")
qt_add_resources(alicehub_desktop_app "modifier" PREFIX "/data" BASE data FILES data/modifier-catalog.json)
qt_add_resources(alicehub_desktop_app "docs" PREFIX "/docs" FILES "${ALICEHUB_REPO_ROOT}/docs/online-download-terms.md")
qt_add_resources(alicehub_desktop_app "artwork" PREFIX "/artwork" FILES ${ARTWORK_FILES} "${ARTWORK_INDEX}")

# ---- GUI ----
qt_add_executable(alicehub-linux src/main.cpp src/tray.cpp src/tray.h)

set_source_files_properties(qml/I18n.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Qt 6.8+: QTP0004 wants a qmldir in every QML subdirectory. Our pages/ and components/ are plain
# resource folders resolved by file path, so keep the old behaviour explicitly instead of warning.
if(COMMAND qt_policy)
    qt_policy(SET QTP0004 OLD)
endif()
qt_add_qml_module(alicehub-linux
    URI org.alicehub.app
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/I18n.qml
        qml/pages/LibraryPage.qml
        qml/pages/GameDetailPage.qml
        qml/pages/StorePage.qml
        qml/pages/DownloadsPage.qml
        qml/pages/SavesPage.qml
        qml/pages/ImportPage.qml
        qml/pages/SettingsPage.qml
        qml/pages/CloudSyncPage.qml
        qml/pages/DeveloperPage.qml
        qml/pages/HelpPage.qml
        qml/pages/RuntimePage.qml
        qml/pages/ModsPage.qml
        qml/pages/Rance10UidPage.qml
        qml/pages/SaveEditorPage.qml
        qml/pages/InputPage.qml
        qml/pages/TranslationPage.qml
        qml/components/GameCard.qml
        qml/components/Badge.qml
        qml/components/EngineBadge.qml
        qml/components/CoverImage.qml
        qml/components/PerfHud.qml
        qml/components/PerfOverlayWindow.qml
        qml/components/SubtitleWindow.qml
        qml/components/OnboardingDialog.qml
        qml/components/OfficialStoreDialog.qml
)

target_link_libraries(alicehub-linux PRIVATE alicehub_desktop_app
    Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::Kirigami KF6::I18n KF6::CoreAddons)
if(TARGET KF6::I18nQml)
    target_link_libraries(alicehub-linux PRIVATE KF6::I18nQml)
    target_compile_definitions(alicehub-linux PRIVATE ALICEHUB_HAVE_I18NQML)
endif()
target_compile_definitions(alicehub-linux PRIVATE APP_VERSION_STR="${PROJECT_VERSION}"
    ALICEHUB_GIT_COMMIT_STR="${ALICEHUB_GIT_COMMIT}")
if(TARGET KF6::StatusNotifierItem)
    target_compile_definitions(alicehub-linux PRIVATE HAVE_KSNI)
    target_link_libraries(alicehub-linux PRIVATE KF6::StatusNotifierItem)
endif()
if(TARGET KF6::Notifications)
    target_compile_definitions(alicehub-linux PRIVATE HAVE_KNOTIFICATIONS)
    target_link_libraries(alicehub-linux PRIVATE KF6::Notifications)
endif()

install(TARGETS alicehub-linux RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.alicehub.AliceHub.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/org.alicehub.AliceHub.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
# App icon: the upstream AliceHub launcher icon (256x256 PNG, shared with Android / Steam Deck).
install(FILES "${ALICEHUB_REPO_ROOT}/project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps RENAME org.alicehub.AliceHub.png)

if(ALICEHUB_DESKTOP_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
