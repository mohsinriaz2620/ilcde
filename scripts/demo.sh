#!/usr/bin/env bash
set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN_DIR="${PROJECT_ROOT}/bin"
DATASET_DIR="${PROJECT_ROOT}/datasets"

ILCDE_BIN="${BIN_DIR}/ilcde"
DS_TEST_BIN="${BIN_DIR}/ilcde_tests"
P2_TEST_BIN="${BIN_DIR}/test_phase2"
P3_TEST_BIN="${BIN_DIR}/test_phase3"
SYS_TEST_BIN="${BIN_DIR}/test_system"

SRS_LOG="${DATASET_DIR}/00_srs_example.log"
REPETITIVE_LOG="${DATASET_DIR}/01_highly_repetitive.log"
TEMPLATE_LOG="${DATASET_DIR}/02_template_variables.log"
UNIQUE_LOG="${DATASET_DIR}/03_mostly_unique.log"
MIXED_LOG="${DATASET_DIR}/04_mixed_realistic.log"

DEMO_SRS_ARCHIVE="${BIN_DIR}/demo_srs.ilcde"
DEMO_MIXED_ARCHIVE="${BIN_DIR}/demo_mixed.ilcde"
DEMO_MIXED_RESTORED="${BIN_DIR}/demo_mixed.restored.log"

cleanup() {
    rm -f "${DEMO_SRS_ARCHIVE}" "${DEMO_MIXED_ARCHIVE}" "${DEMO_MIXED_RESTORED}"
}
trap cleanup EXIT

sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | awk '{print $1}'
    else
        shasum -a 256 "$1" | awk '{print $1}'
    fi
}

echo "========================================================================"
echo " ILCDE v1.0.0 - Automated 4-Act End-to-End Demonstration (POSIX)"
echo "========================================================================"

if [[ ! -x "${ILCDE_BIN}" || ! -x "${DS_TEST_BIN}" || ! -x "${P2_TEST_BIN}" || ! -x "${P3_TEST_BIN}" || ! -x "${SYS_TEST_BIN}" ]]; then
    echo ""
    echo "[SETUP] One or more binaries missing in bin/. Running scripts/build.sh..."
    "${PROJECT_ROOT}/scripts/build.sh"
fi

# Act 1: SRS Section 1.2 Walkthrough
echo ""
echo "------------------------------------------------------------------------"
echo " ACT 1: SRS Section 1.2 Walkthrough (Template Extraction & Header Stats)"
echo "------------------------------------------------------------------------"
echo "[Input: datasets/00_srs_example.log]"
sed 's/^/  /' "${SRS_LOG}"
echo ""
"${ILCDE_BIN}" compress "${SRS_LOG}" "${DEMO_SRS_ARCHIVE}" --top 5
echo ""
"${ILCDE_BIN}" stats "${DEMO_SRS_ARCHIVE}"

# Act 2: Lossless Byte-Exact & SHA-256 Proof
echo ""
echo "------------------------------------------------------------------------"
echo " ACT 2: Lossless Byte-Exact Decompression & SHA-256 Proof"
echo "------------------------------------------------------------------------"
"${ILCDE_BIN}" compress "${MIXED_LOG}" "${DEMO_MIXED_ARCHIVE}" --top 5
echo ""
"${ILCDE_BIN}" decompress "${DEMO_MIXED_ARCHIVE}" "${DEMO_MIXED_RESTORED}"
echo ""
"${ILCDE_BIN}" verify "${MIXED_LOG}" "${DEMO_MIXED_RESTORED}"

ORIG_HASH="$(sha256_file "${MIXED_LOG}")"
RESTORED_HASH="$(sha256_file "${DEMO_MIXED_RESTORED}")"
echo "  SHA-256 (Original): ${ORIG_HASH}"
echo "  SHA-256 (Restored): ${RESTORED_HASH}"
if [[ "${ORIG_HASH}" != "${RESTORED_HASH}" ]]; then
    echo "ERROR: SHA-256 mismatch between original and restored files!" >&2
    exit 1
fi
echo "  [SHA-256 MATCH] 0-byte delta confirmed on 04_mixed_realistic.log."

# Act 3: Live ConsoleMenu DSA Operations CRUD Showcase & 4-Dataset Matrix
echo ""
echo "------------------------------------------------------------------------"
echo " ACT 3A: Live Menu-Driven ConsoleMenu DSA CRUD Showcase"
echo "------------------------------------------------------------------------"
"${ILCDE_BIN}" menu <<'EOF'
6
1
[10:01:00] ERROR Connection timeout at server 192.168.1.10
1
[10:02:00] ERROR Connection timeout at server 192.168.1.11
1
[10:03:00] INFO User login succeeded for id 42
2
[12:59:59] ERROR Connection timeout at server 10.0.0.9
3
0
15
5
4
1
7
0
0
EOF

echo ""
echo "------------------------------------------------------------------------"
echo " ACT 3B: 4-Dataset Baseline (Raw LZ77) vs. Intelligent (ILCDE) Matrix"
echo "------------------------------------------------------------------------"
for ds in "${REPETITIVE_LOG}" "${TEMPLATE_LOG}" "${UNIQUE_LOG}" "${MIXED_LOG}"; do
    echo ""
    "${ILCDE_BIN}" compare "${ds}"
done

# Act 4: Full Automated Test Suite
echo ""
echo "------------------------------------------------------------------------"
echo " ACT 4: Full Automated Test Suite (Phase 1 - Phase 4.3)"
echo "------------------------------------------------------------------------"
echo ""
"${DS_TEST_BIN}"
echo ""
"${P2_TEST_BIN}"
echo ""
"${P3_TEST_BIN}"
echo ""
"${SYS_TEST_BIN}"

echo ""
echo "========================================================================"
echo " [DEMO COMPLETE] All 4 acts passed with zero errors."
echo "========================================================================"
