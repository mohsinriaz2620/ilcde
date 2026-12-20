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

echo "[BUILD] Success: ${BIN_DIR}/ilcde and ${BIN_DIR}/ilcde_tests"
