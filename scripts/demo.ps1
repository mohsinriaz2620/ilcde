$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$BinDir = Join-Path $ProjectRoot "bin"
$DatasetDir = Join-Path $ProjectRoot "datasets"

$IlcdeExe = Join-Path $BinDir "ilcde.exe"
$DsTestExe = Join-Path $BinDir "ilcde_tests.exe"
$P2TestExe = Join-Path $BinDir "test_phase2.exe"
$P3TestExe = Join-Path $BinDir "test_phase3.exe"
$SysTestExe = Join-Path $BinDir "test_system.exe"

$SrsLog = Join-Path $DatasetDir "00_srs_example.log"
$RepetitiveLog = Join-Path $DatasetDir "01_highly_repetitive.log"
$TemplateLog = Join-Path $DatasetDir "02_template_variables.log"
$UniqueLog = Join-Path $DatasetDir "03_mostly_unique.log"
$MixedLog = Join-Path $DatasetDir "04_mixed_realistic.log"

$DemoSrsArchive = Join-Path $BinDir "demo_srs.ilcde"
$DemoMixedArchive = Join-Path $BinDir "demo_mixed.ilcde"
$DemoMixedRestored = Join-Path $BinDir "demo_mixed.restored.log"

function Invoke-CheckedExe {
    param(
        [string]$ExePath,
        [string[]]$Arguments,
        [string]$Label
    )
    & $ExePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

try {
    Write-Host "========================================================================"
    Write-Host " ILCDE v1.0.0 - Automated 4-Act End-to-End Demonstration (Windows)"
    Write-Host "========================================================================"

    if (-not (Test-Path $IlcdeExe) -or -not (Test-Path $DsTestExe) -or
        -not (Test-Path $P2TestExe) -or -not (Test-Path $P3TestExe) -or
        -not (Test-Path $SysTestExe)) {
        Write-Host ""
        Write-Host "[SETUP] One or more binaries missing in bin/. Running scripts/build.ps1..."
        & (Join-Path $PSScriptRoot "build.ps1")
        if ($LASTEXITCODE -ne 0) {
            throw "Build script failed with exit code $LASTEXITCODE"
        }
    }

    # Act 1: SRS Section 1.2 Walkthrough
    Write-Host ""
    Write-Host "------------------------------------------------------------------------"
    Write-Host " ACT 1: SRS Section 1.2 Walkthrough (Template Extraction & Header Stats)"
    Write-Host "------------------------------------------------------------------------"
    Write-Host "[Input: datasets/00_srs_example.log]"
    Get-Content -Path $SrsLog | ForEach-Object { Write-Host "  $_" }
    Write-Host ""
    Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("compress", $SrsLog, $DemoSrsArchive, "--top", "5") -Label "Act 1 compress"
    Write-Host ""
    Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("stats", $DemoSrsArchive) -Label "Act 1 stats"

    # Act 2: Lossless Byte-Exact & SHA-256 Proof
    Write-Host ""
    Write-Host "------------------------------------------------------------------------"
    Write-Host " ACT 2: Lossless Byte-Exact Decompression & SHA-256 Proof"
    Write-Host "------------------------------------------------------------------------"
    Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("compress", $MixedLog, $DemoMixedArchive, "--top", "5") -Label "Act 2 compress"
    Write-Host ""
    Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("decompress", $DemoMixedArchive, $DemoMixedRestored) -Label "Act 2 decompress"
    Write-Host ""
    Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("verify", $MixedLog, $DemoMixedRestored) -Label "Act 2 verify"

    $OrigHash = (Get-FileHash -Path $MixedLog -Algorithm SHA256).Hash
    $RestoredHash = (Get-FileHash -Path $DemoMixedRestored -Algorithm SHA256).Hash
    Write-Host "  SHA-256 (Original): $OrigHash"
    Write-Host "  SHA-256 (Restored): $RestoredHash"
    if ($OrigHash -ne $RestoredHash) {
        throw "SHA-256 mismatch between original and restored files!"
    }
    Write-Host "  [SHA-256 MATCH] 0-byte delta confirmed on 04_mixed_realistic.log."

    # Act 3: Live ConsoleMenu DSA Operations CRUD Showcase & 4-Dataset Benchmark Matrix
    Write-Host ""
    Write-Host "------------------------------------------------------------------------"
    Write-Host " ACT 3A: Live Menu-Driven ConsoleMenu DSA CRUD Showcase"
    Write-Host "------------------------------------------------------------------------"
    $MenuScript = @(
        "6",
        "1",
        "[10:01:00] ERROR Connection timeout at server 192.168.1.10",
        "1",
        "[10:02:00] ERROR Connection timeout at server 192.168.1.11",
        "1",
        "[10:03:00] INFO User login succeeded for id 42",
        "2",
        "[12:59:59] ERROR Connection timeout at server 10.0.0.9",
        "3",
        "0",
        "15",
        "5",
        "4",
        "1",
        "7",
        "0",
        "0"
    ) -join "`n"
    $MenuScript = $MenuScript + "`n"
    $MenuScript | & $IlcdeExe menu
    if ($LASTEXITCODE -ne 0) {
        throw "Act 3A ConsoleMenu showcase failed with exit code $LASTEXITCODE"
    }

    Write-Host ""
    Write-Host "------------------------------------------------------------------------"
    Write-Host " ACT 3B: 4-Dataset Baseline (Raw LZ77) vs. Intelligent (ILCDE) Matrix"
    Write-Host "------------------------------------------------------------------------"
    $Datasets = @($RepetitiveLog, $TemplateLog, $UniqueLog, $MixedLog)
    foreach ($Ds in $Datasets) {
        Write-Host ""
        Invoke-CheckedExe -ExePath $IlcdeExe -Arguments @("compare", $Ds) -Label ("Act 3B compare " + (Split-Path $Ds -Leaf))
    }

    # Act 4: Full Automated Test Suite (48,119 Assertions)
    Write-Host ""
    Write-Host "------------------------------------------------------------------------"
    Write-Host " ACT 4: Full Automated Test Suite (Phase 1 - Phase 4.3)"
    Write-Host "------------------------------------------------------------------------"
    Write-Host ""
    Invoke-CheckedExe -ExePath $DsTestExe -Arguments @() -Label "Phase 1 DSA tests (ilcde_tests.exe)"
    Write-Host ""
    Invoke-CheckedExe -ExePath $P2TestExe -Arguments @() -Label "Phase 2 pipeline tests (test_phase2.exe)"
    Write-Host ""
    Invoke-CheckedExe -ExePath $P3TestExe -Arguments @() -Label "Phase 3 compression/container tests (test_phase3.exe)"
    Write-Host ""
    Invoke-CheckedExe -ExePath $SysTestExe -Arguments @() -Label "Phase 4 system/rubric tests (test_system.exe)"

    Write-Host ""
    Write-Host "========================================================================"
    Write-Host " [DEMO COMPLETE] All 4 acts passed with zero errors."
    Write-Host "========================================================================"
}
finally {
    Remove-Item -Path $DemoSrsArchive, $DemoMixedArchive, $DemoMixedRestored -Force -ErrorAction SilentlyContinue
}
