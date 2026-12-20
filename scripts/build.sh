#!/usr/bin/env bash
set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN_DIR="${PROJECT_ROOT}/bin"
mkdir -p "${BIN_DIR}"

CXX="${CXX:-g++}"
CXXFLAGS=(-std=c++17 -O3 -Wall -Wextra -Werror -I"${PROJECT_ROOT}/include")

mapfile -t SRC_FILES < <(find "${PROJECT_ROOT}/src" -maxdepth 1 -name '*.cpp' | sort)
LIB_SRC_FILES=()
for f in "${SRC_FILES[@]}"; do
    if [[ "$(basename "$f")" != "main.cpp" ]]; then
        LIB_SRC_FILES+=("$f")
    fi
done

echo "[BUILD] Compiling ilcde..."
"${CXX}" "${CXXFLAGS[@]}" "${SRC_FILES[@]}" -o "${BIN_DIR}/ilcde"

echo "[BUILD] Compiling ilcde_tests..."
"${CXX}" "${CXXFLAGS[@]}" "${LIB_SRC_FILES[@]}" "${PROJECT_ROOT}/tests/test_ds.cpp" -o "${BIN_DIR}/ilcde_tests"

if [[ -f "${PROJECT_ROOT}/tests/test_phase2.cpp" ]]; then
    echo "[BUILD] Compiling test_phase2..."
    "${CXX}" "${CXXFLAGS[@]}" "${LIB_SRC_FILES[@]}" "${PROJECT_ROOT}/tests/test_phase2.cpp" -o "${BIN_DIR}/test_phase2"
fi

if [[ -f "${PROJECT_ROOT}/tests/test_phase3.cpp" ]]; then
    echo "[BUILD] Compiling test_phase3..."
    "${CXX}" "${CXXFLAGS[@]}" "${LIB_SRC_FILES[@]}" "${PROJECT_ROOT}/tests/test_phase3.cpp" -o "${BIN_DIR}/test_phase3"
fi

if [[ -f "${PROJECT_ROOT}/tests/test_system.cpp" ]]; then
    echo "[BUILD] Compiling test_system..."
    "${CXX}" "${CXXFLAGS[@]}" "${LIB_SRC_FILES[@]}" "${PROJECT_ROOT}/tests/test_system.cpp" -o "${BIN_DIR}/test_system"
fi

echo "[BUILD] Success: all targets built in ${BIN_DIR}"
