$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$BinDir = Join-Path $ProjectRoot "bin"
New-Item -ItemType Directory -Force -Path $BinDir | Out-Null

$Compiler = "g++"
$Flags = @("-std=c++17", "-O3", "-Wall", "-Wextra", "-Werror", "-I$ProjectRoot\include")

$SrcFiles = @(Get-ChildItem -Path (Join-Path $ProjectRoot "src") -Filter "*.cpp" | Sort-Object Name | ForEach-Object { $_.FullName })
$LibSrcFiles = @($SrcFiles | Where-Object { (Split-Path $_ -Leaf) -ne "main.cpp" })

$AppOut = Join-Path $BinDir "ilcde.exe"
$DsTestOut = Join-Path $BinDir "ilcde_tests.exe"
$P2TestOut = Join-Path $BinDir "test_phase2.exe"
$P3TestOut = Join-Path $BinDir "test_phase3.exe"
$SysTestOut = Join-Path $BinDir "test_system.exe"
$StreamTestOut = Join-Path $BinDir "test_streaming.exe"
$BenchOut = Join-Path $BinDir "bench_algorithms.exe"

Write-Host "[BUILD] Compiling ilcde.exe..."
$AppArgs = @($Flags) + $SrcFiles + @("-o", $AppOut)
& $Compiler @AppArgs
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build ilcde.exe (exit code $LASTEXITCODE)"
}

$DsTestSrc = Join-Path $ProjectRoot "tests\test_ds.cpp"
Write-Host "[BUILD] Compiling ilcde_tests.exe..."
$DsTestArgs = @($Flags) + $LibSrcFiles + @($DsTestSrc, "-o", $DsTestOut)
& $Compiler @DsTestArgs
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build ilcde_tests.exe (exit code $LASTEXITCODE)"
}

$P2TestSrc = Join-Path $ProjectRoot "tests\test_phase2.cpp"
if (Test-Path $P2TestSrc) {
    Write-Host "[BUILD] Compiling test_phase2.exe..."
    $P2TestArgs = @($Flags) + $LibSrcFiles + @($P2TestSrc, "-o", $P2TestOut)
    & $Compiler @P2TestArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build test_phase2.exe (exit code $LASTEXITCODE)"
    }
}

$P3TestSrc = Join-Path $ProjectRoot "tests\test_phase3.cpp"
if (Test-Path $P3TestSrc) {
    Write-Host "[BUILD] Compiling test_phase3.exe..."
    $P3TestArgs = @($Flags) + $LibSrcFiles + @($P3TestSrc, "-o", $P3TestOut)
    & $Compiler @P3TestArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build test_phase3.exe (exit code $LASTEXITCODE)"
    }
}

$SysTestSrc = Join-Path $ProjectRoot "tests\test_system.cpp"
if (Test-Path $SysTestSrc) {
    Write-Host "[BUILD] Compiling test_system.exe..."
    $SysTestArgs = @($Flags) + $LibSrcFiles + @($SysTestSrc, "-o", $SysTestOut)
    & $Compiler @SysTestArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build test_system.exe (exit code $LASTEXITCODE)"
    }
}

$StreamTestSrc = Join-Path $ProjectRoot "tests\test_streaming.cpp"
if (Test-Path $StreamTestSrc) {
    Write-Host "[BUILD] Compiling test_streaming.exe..."
    $StreamTestArgs = @($Flags) + $LibSrcFiles + @($StreamTestSrc, "-o", $StreamTestOut)
    & $Compiler @StreamTestArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build test_streaming.exe (exit code $LASTEXITCODE)"
    }
}

$BenchSrc = Join-Path $ProjectRoot "tests\bench_algorithms.cpp"
if (Test-Path $BenchSrc) {
    Write-Host "[BUILD] Compiling bench_algorithms.exe..."
    $BenchArgs = @($Flags) + $LibSrcFiles + @($BenchSrc, "-o", $BenchOut)
    & $Compiler @BenchArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build bench_algorithms.exe (exit code $LASTEXITCODE)"
    }
}

Write-Host "[BUILD] Success: all targets built in $BinDir"
