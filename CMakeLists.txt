# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612 (Qbitra additions and modifications)
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612 (Qbitra additions and modifications)
# Derived from the qBittorrent build configuration; Qbitra adaptations, 2026-11-25.

cmake_minimum_required(VERSION 3.21 FATAL_ERROR)
project(Qbitra VERSION 0.1.1 DESCRIPTION "A native Qt remote client for qBittorrent WebAPI" LANGUAGES CXX)
# Approved releases use an empty suffix; development builds retain a dev suffix.
set(QBITRA_VERSION_SUFFIX "")
set(QBITRA_VERSION "${PROJECT_VERSION}${QBITRA_VERSION_SUFFIX}")
set(QBITRA_SOURCE_REVISION "unavailable")
set(QBITRA_SOURCE_DIRTY "unknown")
find_package(Git QUIET)
if (Git_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE QBITRA_SOURCE_REVISION
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=normal
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE source_changes
        COMMAND_ERROR_IS_FATAL ANY)
    if (source_changes)
        set(QBITRA_SOURCE_DIRTY "true")
    else()
        set(QBITRA_SOURCE_DIRTY "false")
    endif()
endif()
string(TIMESTAMP QBITRA_CONFIGURED_AT "%Y-%m-%dT%H:%M:%SZ" UTC)
configure_file(cmake/build-info.json.in build-info.json @ONLY)
if (WIN32)
    enable_language(RC)
endif()
set(minQt6Version 6.6.0)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Modules")
option(REMOTE_CONNECTION_UI "Build the native remote client" ON)
option(MSVC_RUNTIME_DYNAMIC "Use the dynamic MSVC runtime" ON)
set(QBITRA_MSVC_INCLUDE_PREFIX "" CACHE STRING "Localized MSVC showIncludes prefix")
if (MSVC AND QBITRA_MSVC_INCLUDE_PREFIX)
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${QBITRA_MSVC_INCLUDE_PREFIX}")
endif()
find_package(Qt6 ${minQt6Version} REQUIRED COMPONENTS Core Network)
include(CommonConfig)
add_subdirectory(src/remote)

option(BUILD_TESTING "Build the remote client regression tests" OFF)
include(CTest)
if (BUILD_TESTING AND REMOTE_CONNECTION_UI)
    add_subdirectory(tests/remote)
endif()
