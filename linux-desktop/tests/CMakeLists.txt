find_package(Qt6 REQUIRED COMPONENTS Test)

function(alicehub_test name)
    qt_add_executable(${name} ${name}.cpp testutil.h)
    target_link_libraries(${name} PRIVATE alicehub_desktop_app Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    # No keyring / display in CI: tests must not depend on a session bus or a GPU.
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ALICEHUB_NO_KEYRING=1;ALICEHUB_ASSUME_UNSANDBOXED=1" LABELS unit)
endfunction()

alicehub_test(tst_settings)
alicehub_test(tst_library)
alicehub_test(tst_launchplan)
alicehub_test(tst_core)
alicehub_test(tst_runtime)
alicehub_test(tst_translation)
alicehub_test(tst_features)
# Engine-side translation client: the exact header the POSIX engines compile.
add_executable(translation_probe translation_probe.c)
target_include_directories(translation_probe PRIVATE "${ALICEHUB_REPO_ROOT}/cmake/windows")
target_compile_definitions(tst_translation PRIVATE ALICEHUB_TRANSLATION_PROBE="$<TARGET_FILE:translation_probe>")
add_dependencies(tst_translation translation_probe)

# Every page must load (QML errors fail the run) and render a screenshot offscreen.
set(ALICEHUB_UI_PAGES library store downloads saves import settings developer help)
foreach(page IN LISTS ALICEHUB_UI_PAGES)
    add_test(NAME ui_page_${page}
             COMMAND ${CMAKE_COMMAND} -E env QT_QPA_PLATFORM=offscreen ALICEHUB_NO_KEYRING=1
                     ALICEHUB_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/ui-root
                     $<TARGET_FILE:alicehub-linux> --page ${page} --screenshot ${CMAKE_CURRENT_BINARY_DIR}/ui-${page}.png)
    set_tests_properties(ui_page_${page} PROPERTIES LABELS ui
        FAIL_REGULAR_EXPRESSION "alicehub[^ ]*\\.qml:[0-9]+:[0-9]*:? *(TypeError|ReferenceError|[^\\r\\n]*is not a type|Cannot assign|Unable to assign|[^\\r\\n]*Error)")
endforeach()

# Sub-pages and dialogs that need no game data (--view).
set(ALICEHUB_UI_VIEWS "settings:input" "settings:translation" "settings:cloudsync" "library:onboarding" "settings:migrate"
    "settings:cache" "settings:terms" "developer:export")
foreach(pv IN LISTS ALICEHUB_UI_VIEWS)
    string(REPLACE ":" ";" parts "${pv}")
    list(GET parts 0 page)
    list(GET parts 1 view)
    add_test(NAME ui_view_${view}
             COMMAND ${CMAKE_COMMAND} -E env QT_QPA_PLATFORM=offscreen ALICEHUB_NO_KEYRING=1
                     ALICEHUB_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/ui-root
                     $<TARGET_FILE:alicehub-linux> --page ${page} --view ${view} --screenshot ${CMAKE_CURRENT_BINARY_DIR}/ui-view-${view}.png)
    set_tests_properties(ui_view_${view} PROPERTIES LABELS ui
        FAIL_REGULAR_EXPRESSION "alicehub[^ ]*\\.qml:[0-9]+:[0-9]*:? *(TypeError|ReferenceError|[^\\r\\n]*is not a type|Cannot assign|Unable to assign|[^\\r\\n]*Error)")
endforeach()

# End-to-end UI run with sample data: every page, sub-page and dialog, including runtime controls,
# subtitles and the FPS overlay driven by the stub engine over the real mailbox / socket / telemetry.
find_program(PYTHON3 python3)
find_program(UNZIP unzip)
if(PYTHON3 AND UNZIP)
    add_test(NAME ui_screenshots_all
             COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/../tools/screenshots/make-screenshots.sh $<TARGET_FILE:alicehub-linux> ${CMAKE_CURRENT_BINARY_DIR}/screenshots)
    set_tests_properties(ui_screenshots_all PROPERTIES LABELS ui TIMEOUT 600)
endif()

