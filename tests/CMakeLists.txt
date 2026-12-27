add_executable(render-cases render_cases.cpp)
target_link_libraries(render-cases PRIVATE papercraft)

# Drives the window without a screen and writes what it sees, with pictures.
add_executable(window-check window_check.cpp
    ../src/alignmentdialog.cpp ../src/alignmentdialog.h
    ../src/fitpanel.cpp ../src/fitpanel.h
    ../src/flowlayout.cpp ../src/flowlayout.h
    ../src/journeyview.cpp ../src/journeyview.h
    ../src/layoutview.cpp ../src/layoutview.h
    ../src/mainwindow.cpp ../src/mainwindow.h
    ../src/messages.cpp ../src/messages.h
    ../src/pagepreview.cpp ../src/pagepreview.h
    ../src/profilesdialog.cpp ../src/profilesdialog.h
    ../src/settingscontrols.cpp ../src/settingscontrols.h
    ../src/trail.cpp ../src/trail.h)
target_link_libraries(window-check PRIVATE papercraft Qt6::Widgets)

# Every step of window-check runs by itself with ctest, as window-NAME: window/run.sh gives the step
# stand-ins for lp, lpstat and lpoptions, files, settings and a font of its own, and compares what the
# window showed with window/expected/NAME.txt. The steps are read from window_check.cpp, so a new step
# runs without being listed here.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS window_check.cpp)
file(STRINGS window_check.cpp WINDOW_STEP_LINES REGEX "if \\(step == \"[a-z0-9-]+\"\\) {")
foreach(LINE ${WINDOW_STEP_LINES})
    string(REGEX REPLACE ".*step == \"([a-z0-9-]+)\".*" "\\1" STEP "${LINE}")
    add_test(NAME window-${STEP}
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/window/run.sh $<TARGET_FILE:window-check>
            ${CMAKE_CURRENT_BINARY_DIR}/window/${STEP} ${STEP})
    # A step that draws 250 pages takes minutes on a slow computer.
    set_tests_properties(window-${STEP} PROPERTIES TIMEOUT 900)
endforeach()

# The rules for the profiles the app comes with, and what the person can do to profiles. Runs with ctest.
find_package(Qt6 REQUIRED COMPONENTS Test)
add_executable(profile-checks profile_checks.cpp)
target_link_libraries(profile-checks PRIVATE papercraft Qt6::Test)
add_test(NAME profile-checks COMMAND profile-checks)

# Where a page's artwork lands on the paper, the turning rule, the paper sizes the cut-off warning names,
# shrinking, and every variant of the words about pages and paper. Runs with ctest; makes its own PDFs.
add_executable(sheet-checks sheet_checks.cpp ../src/messages.cpp ../src/messages.h ../src/fitpanel.cpp ../src/fitpanel.h)
target_link_libraries(sheet-checks PRIVATE papercraft Qt6::Test Qt6::Widgets)
add_test(NAME sheet-checks COMMAND sheet-checks)
set_tests_properties(sheet-checks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The printing plan: the sheets of paper and their order, runs, progress, the print settings of each page,
# and the plan kept between runs. Runs with ctest.
add_executable(plan-checks plan_checks.cpp)
target_link_libraries(plan-checks PRIVATE papercraft Qt6::Test)
add_test(NAME plan-checks COMMAND plan-checks)

# What the app does when a file or a program it runs misbehaves: a color profile made to use up memory, an
# older heif-dec, and a program that never answers. Runs with ctest; makes its own files and stand-in programs.
add_executable(guard-checks guard_checks.cpp)
target_link_libraries(guard-checks PRIVATE papercraft Qt6::Test)
add_test(NAME guard-checks COMMAND guard-checks)

# The app as a program: the words it prints for a terminal, and a copy started while another runs handing
# over its files. Runs with ctest; starts the app itself, with folders of its own.
add_executable(app-checks app_checks.cpp ../src/onecopy.cpp ../src/onecopy.h)
target_link_libraries(app-checks PRIVATE papercraft Qt6::Test Qt6::Network)
add_dependencies(app-checks papercraft-print-et8550)
add_test(NAME app-checks
    COMMAND ${CMAKE_COMMAND} -E env APP=$<TARGET_FILE:papercraft-print-et8550>
        STANDINS=${CMAKE_CURRENT_SOURCE_DIR}/window/programs $<TARGET_FILE:app-checks>)

# The script that drafts a release for a version tag, .github/scripts/draft-release.sh, with a stand-in for
# gh: the release it makes for a new tag, the release it prints for a rehearsal, and what it does for a tag
# that has a draft or a published release. Runs with ctest; reaches nothing on GitHub. The script, its test
# and the stand-in are the same files in every project that uses them.
add_test(NAME draft-release
    COMMAND sh ${CMAKE_SOURCE_DIR}/.github/scripts/draft-release-test.sh ${CMAKE_CURRENT_BINARY_DIR}/release)
