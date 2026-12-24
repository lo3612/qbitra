# SPDX-FileCopyrightText: 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
# 复用每次都会执行的现有目标，不能只在配置时或 CTest 中校验。
add_custom_command(TARGET qbitra_translations POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" -I
        "${PROJECT_SOURCE_DIR}/tools/check_release_sbom.py" --root "${PROJECT_SOURCE_DIR}"
    COMMENT "Validate release SBOM and embedded legal resources"
    VERBATIM)
