cmake_minimum_required(VERSION 3.25)
project(papercraft-print-et8550 VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.6 REQUIRED COMPONENTS Core Gui Network Widgets)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# Every number a page is drawn with is worked out the same way on every computer: a multiply and an add
# stay two steps, never one fused step that rounds differently.
add_compile_options(-Wall -Wextra -ffp-contract=off)

# Everything but the window, so the checks in tests/ can use it too.
add_library(papercraft STATIC
    src/advice.cpp
    src/alignment.cpp
    src/colorprofile.cpp
    src/commands.cpp
    src/dots.cpp
    src/et8550.cpp
    src/fit.cpp
    src/ink.cpp
    src/openfile.cpp
    src/pdffile.cpp
    src/photofile.cpp
    src/photonotes.cpp
    src/plaintiff.cpp
    src/plan.cpp
    src/printer.cpp
    src/printers.cpp
    src/profileedits.cpp
    src/profiles.cpp
    src/resize.cpp
    src/sheet.cpp
)
target_include_directories(papercraft PUBLIC src)
target_compile_definitions(papercraft PUBLIC APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(papercraft PUBLIC Qt6::Core Qt6::Gui ZLIB::ZLIB Threads::Threads)

add_executable(papercraft-print-et8550
    src/main.cpp
    src/alignmentdialog.cpp src/alignmentdialog.h
    src/fitpanel.cpp src/fitpanel.h
    src/flowlayout.cpp src/flowlayout.h
    src/journeyview.cpp src/journeyview.h
    src/layoutview.cpp src/layoutview.h
    src/mainwindow.cpp src/mainwindow.h
    src/messages.cpp src/messages.h
    src/onecopy.cpp src/onecopy.h
    src/pagepreview.cpp src/pagepreview.h
    src/profilesdialog.cpp src/profilesdialog.h
    src/settingscontrols.cpp src/settingscontrols.h
    src/trail.cpp src/trail.h
)
target_link_libraries(papercraft-print-et8550 PRIVATE papercraft Qt6::Network Qt6::Widgets)
qt_add_resources(papercraft-print-et8550 icon PREFIX "/" BASE packaging/icons FILES packaging/icons/papercraft-print-et8550.svg)

include(GNUInstallDirs)
install(TARGETS papercraft-print-et8550 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/papercraft-print-et8550.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# The icon, and simpler drawings of it for the sizes where its details would blur.
set(ICONS ${CMAKE_INSTALL_DATADIR}/icons/hicolor)
install(FILES packaging/icons/papercraft-print-et8550.svg DESTINATION ${ICONS}/scalable/apps)
foreach(SIZE 16 22)
    install(FILES packaging/icons/papercraft-print-et8550-${SIZE}.svg DESTINATION ${ICONS}/${SIZE}x${SIZE}/apps
        RENAME papercraft-print-et8550.svg)
endforeach()
install(FILES packaging/io.github.christopher_straut.papercraft-print-et8550.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)

option(BUILD_CHECKS "Build the programs in tests/ that check the app's output" OFF)
if(BUILD_CHECKS)
    enable_testing()
    add_subdirectory(tests)
endif()
