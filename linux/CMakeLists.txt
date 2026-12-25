cmake_minimum_required(VERSION 3.22)
project(PDFViewer VERSION 1.0.0 LANGUAGES CXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    message(FATAL_ERROR "This Linux build uses the x86-64 PDFium distribution.")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
set(CMAKE_INSTALL_RPATH "$ORIGIN")
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
include(CTest)
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets PrintSupport DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FONTS REQUIRED IMPORTED_TARGET fontconfig freetype2 fribidi)

# Match the Windows PDFium revision. A pre-extracted copy works offline.
set(PDFIUM_ROOT "${CMAKE_BINARY_DIR}/deps/pdfium" CACHE PATH "Extracted PDFium for Linux x86-64")
set(PDFIUM_SO "${PDFIUM_ROOT}/lib/libpdfium.so")
if(NOT EXISTS "${PDFIUM_SO}")
    set(archive "${CMAKE_BINARY_DIR}/pdfium-linux-x64.tgz")
    file(DOWNLOAD
        "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/8206/pdfium-linux-x64.tgz"
        "${archive}" TLS_VERIFY ON
        EXPECTED_HASH SHA256=d9a0530e58ba813240eb699ad47c1c699e4dd6f967941b4a76ca1e9e61f38d89)
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${PDFIUM_ROOT}")
endif()
file(SHA256 "${PDFIUM_SO}" PDFIUM_HASH)
if(NOT PDFIUM_HASH STREQUAL "155894819b97509b65f52d3577e6bd765dd3126b40540243e8ae2c3c5555f08d")
    message(FATAL_ERROR "PDFium checksum mismatch. Use the pinned chromium/8206 Linux x64 archive.")
endif()
file(STRINGS "${PDFIUM_ROOT}/args.gn" PDFIUM_OPTIONS)
foreach(flag IN ITEMS pdf_enable_v8 pdf_enable_xfa is_component_build is_debug)
    if(NOT "${flag} = false" IN_LIST PDFIUM_OPTIONS)
        message(FATAL_ERROR "Unexpected PDFium build setting for ${flag}")
    endif()
endforeach()
configure_file("${PDFIUM_SO}" "${CMAKE_BINARY_DIR}/libpdfium.so" COPYONLY)
add_library(pdfium SHARED IMPORTED)
set_target_properties(pdfium PROPERTIES
    IMPORTED_LOCATION "${CMAKE_BINARY_DIR}/libpdfium.so" IMPORTED_NO_SONAME TRUE
    INTERFACE_INCLUDE_DIRECTORIES "${PDFIUM_ROOT}/include")

add_compile_definitions(QT_NO_KEYWORDS)
add_compile_options(-Wall -Wextra -Wpedantic -Wno-missing-field-initializers
    "$<$<CONFIG:Release>:-Os>" "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/..=.")
add_link_options(-Wl,-z,relro,-z,now)
add_library(viewer_engine STATIC ../src/core.cpp ../src/engine.cpp ../src/edit_engine.cpp
    font.cpp storage.cpp)
target_include_directories(viewer_engine PUBLIC ../src PRIVATE .)
target_link_libraries(viewer_engine PUBLIC Qt6::Core pdfium PRIVATE PkgConfig::FONTS)

add_library(viewer_ui STATIC worker.cpp canvas.cpp input.cpp sidebar.cpp theme.cpp print.cpp
    commands.cpp window.cpp session.cpp editing.cpp reading.cpp)
target_include_directories(viewer_ui PUBLIC .)
target_link_libraries(viewer_ui PUBLIC viewer_engine Qt6::Widgets Qt6::DBus Qt6::PrintSupport)

# Version 1 omits resource mtimes, so re-extracting a source archive does not
# change the executable. The PNG already has its own lossless compression.
set_source_files_properties(assets.qrc PROPERTIES AUTORCC_OPTIONS "--compress-algo;none;--format-version;1")
add_executable(pdf-viewer main.cpp assets.qrc)
target_link_libraries(pdf-viewer PRIVATE viewer_ui)

# Keep PDFium private to the viewer. The relative link also works with DESTDIR.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/launcher")
file(CREATE_LINK "../lib/pdf-viewer/pdf-viewer" "${CMAKE_CURRENT_BINARY_DIR}/launcher/pdf-viewer" SYMBOLIC)
install(TARGETS pdf-viewer RUNTIME DESTINATION lib/pdf-viewer)
install(FILES "${PDFIUM_SO}" DESTINATION lib/pdf-viewer)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/launcher/pdf-viewer" DESTINATION bin)
install(FILES pdf-viewer.desktop DESTINATION share/applications)
install(FILES pdf-viewer.png DESTINATION share/icons/hicolor/256x256/apps)
set(docdir "share/doc/osamaradwan-pdf-viewer")
install(FILES README.md NOTICE.txt DESTINATION "${docdir}")
install(FILES "${PDFIUM_ROOT}/LICENSE" "${PDFIUM_ROOT}/VERSION" "${PDFIUM_ROOT}/args.gn"
        DESTINATION "${docdir}/PDFium")
install(DIRECTORY "${PDFIUM_ROOT}/licenses" DESTINATION "${docdir}/PDFium")

if(BUILD_TESTING)
    find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
    add_test(NAME version COMMAND pdf-viewer --version)
    set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION "PDF Viewer 1.0.0-preview.3"
        ENVIRONMENT "DISPLAY=;WAYLAND_DISPLAY=;QT_QPA_PLATFORM=invalid")
    add_executable(engine_tests tests/engine.cpp ../tests/editor_tests.cpp ../tests/tests.cpp)
    target_link_libraries(engine_tests PRIVATE viewer_engine)
    add_test(NAME editor COMMAND engine_tests editor)
    add_test(NAME reader COMMAND engine_tests reader)
    add_executable(platform_tests tests/platform.cpp)
    target_link_libraries(platform_tests PRIVATE viewer_ui)
    add_test(NAME storage_print COMMAND platform_tests)
    set_tests_properties(storage_print PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(gui_tests tests/gui.cpp assets.qrc)
    target_link_libraries(gui_tests PRIVATE viewer_ui Qt6::Test)
    add_test(NAME desktop COMMAND gui_tests)
    set_tests_properties(desktop PROPERTIES TIMEOUT 150)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME verify_copies COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/verify.py")
    set_tests_properties(verify_copies PROPERTIES DEPENDS "editor;storage_print;desktop")
endif()
