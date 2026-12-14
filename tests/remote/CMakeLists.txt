# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Qt6 ${minQt6Version} REQUIRED COMPONENTS Widgets Svg Test)
option(QBITRA_PERFORMANCE_TESTS "Run the longer interactive performance probes in CTest" OFF)
get_target_property(qt_core Qt6::Core IMPORTED_LOCATION_RELEASE)
get_target_property(qt_svg Qt6::Svg IMPORTED_LOCATION_RELEASE)
get_filename_component(qt_bin "${qt_core}" DIRECTORY)
get_filename_component(svg_bin "${qt_svg}" DIRECTORY)
set(test_layout "${CMAKE_CURRENT_BINARY_DIR}/layout")
file(MAKE_DIRECTORY "${test_layout}")
configure_file(run_test.cmake.in run_test.cmake @ONLY)

function(remote_check name)
    add_executable(${name} "${name}.cpp" ${ARGN} "${PROJECT_SOURCE_DIR}/src/icons/icons.qrc")
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${name}")
    target_link_libraries(${name} PRIVATE qbt_remote_widgets Qt6::Test)
    # Keep the migrated test fixtures compatible with their original QString literals.
    if (MSVC)
        target_compile_options(${name} PRIVATE /UQT_NO_CAST_FROM_ASCII /UQT_NO_CAST_TO_ASCII /UQT_NO_CAST_FROM_BYTEARRAY /UQT_USE_QSTRINGBUILDER)
    else()
        target_compile_options(${name} PRIVATE -UQT_NO_CAST_FROM_ASCII -UQT_NO_CAST_TO_ASCII -UQT_NO_CAST_FROM_BYTEARRAY -UQT_USE_QSTRINGBUILDER)
    endif()
    if (WIN32)
        target_link_libraries(${name} PRIVATE Advapi32 Shell32)
    endif()
    add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}" "-DCHECK=$<TARGET_FILE:${name}>"
        "-DMODE=${name}" -P "${CMAKE_CURRENT_BINARY_DIR}/run_test.cmake")
    set_tests_properties(${name} PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
endfunction()

foreach(name parity_network_checks parity_ui_checks stats_checks resource_operations_checks add_checks preadd_rename_checks desktop_checks search_checks rss_checks
        server_admin_checks server_capabilities_checks batch_checks reconnect_checks theme_checks language_restart_checks
        language_pack_checks restart_queue_checks download_queue_checks large_list_checks
        rss_batch_checks content_model_checks sync_store_checks options_interface_checks
        add_layout_probe transfer_performance_probe live_transfer_performance_probe)
    remote_check(${name})
endforeach()
# Test growth now exceeds 90s wall time; keep RUN_SERIAL to avoid Windows clipboard contention.
set_tests_properties(reconnect_checks PROPERTIES TIMEOUT 300)
remote_check(cell_render_checks referencetransferlistdelegate.cpp)
if (WIN32)
    remote_check(shortcut_association_checks)
endif()

# Standalone live compatibility probe. Deliberately not registered with CTest:
# the external harness supplies a running isolated server, sanitized metadata,
# credentials and the evidence path, then runs this executable explicitly.
add_executable(live_compatibility_probe "live_compatibility_probe.cpp")
set_target_properties(live_compatibility_probe PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/live_compatibility_probe")
target_link_libraries(live_compatibility_probe PRIVATE qbt_remote)
if (MSVC)
    target_compile_options(live_compatibility_probe PRIVATE /UQT_NO_CAST_FROM_ASCII /UQT_NO_CAST_TO_ASCII /UQT_NO_CAST_FROM_BYTEARRAY /UQT_USE_QSTRINGBUILDER)
else()
    target_compile_options(live_compatibility_probe PRIVATE -UQT_NO_CAST_FROM_ASCII -UQT_NO_CAST_TO_ASCII -UQT_NO_CAST_FROM_BYTEARRAY -UQT_USE_QSTRINGBUILDER)
endif()
target_compile_definitions(theme_checks PRIVATE "QBITRA_TEST_RCC=\"$<TARGET_FILE:Qt6::rcc>\"")
target_include_directories(desktop_checks PRIVATE "${PROJECT_BINARY_DIR}/generated")
target_compile_definitions(desktop_checks PRIVATE
    "QBITRA_EXPECTED_VERSION=\"${QBITRA_VERSION}\""
    "QBITRA_TEST_BUILD_INFO=\"${PROJECT_BINARY_DIR}/build-info.json\"")
target_compile_definitions(options_interface_checks PRIVATE
    "QBITRA_OPTIONS_UI_PATH=\"${PROJECT_SOURCE_DIR}/src/gui/optionsdialog.ui\""
    "QBITRA_OPTIONS_LONG_TEXT_QM=\"${CMAKE_CURRENT_BINARY_DIR}/language_pack_checks/translations/qbitra_layout_long.qm\"")

find_package(Python3 QUIET COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
    add_test(NAME legal_source_checks COMMAND "${Python3_EXECUTABLE}" -I
        "${CMAKE_CURRENT_SOURCE_DIR}/legal_source_checks.py")
    set_tests_properties(legal_source_checks PROPERTIES TIMEOUT 90)
endif()

function(test_catalog target source output)
    set(catalog "${CMAKE_CURRENT_BINARY_DIR}/${target}/translations/${output}.qm")
    add_custom_command(OUTPUT "${catalog}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/${target}/translations"
        COMMAND "${QBITRA_LRELEASE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/${source}.ts" -qm "${catalog}"
        DEPENDS "fixtures/${source}.ts" VERBATIM)
    set_property(GLOBAL APPEND PROPERTY qbitra_test_catalogs "${catalog}")
endfunction()
test_catalog(parity_ui_checks test_fr qbitra_fr_FR)
file(GLOB fixture_catalogs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/fixtures" "fixtures/qbitra_*.ts" "fixtures/qtbase_*.ts")
foreach(fixture IN LISTS fixture_catalogs)
    get_filename_component(name "${fixture}" NAME_WE)
    test_catalog(language_pack_checks "${name}" "${name}")
endforeach()
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/language_pack_checks/translations")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/language_pack_checks/translations/qbitra_de_DE.qm" "Invalid catalog fixture")
get_property(catalogs GLOBAL PROPERTY qbitra_test_catalogs)
add_custom_target(qbitra_test_catalogs ALL DEPENDS ${catalogs})
add_dependencies(language_pack_checks qbitra_test_catalogs)
add_dependencies(parity_ui_checks qbitra_test_catalogs)
add_dependencies(options_interface_checks qbitra_test_catalogs)
if (NOT QBITRA_PERFORMANCE_TESTS)
    set_tests_properties(transfer_performance_probe live_transfer_performance_probe PROPERTIES DISABLED TRUE)
endif()
set_tests_properties(transfer_performance_probe live_transfer_performance_probe PROPERTIES LABELS performance TIMEOUT 180)
