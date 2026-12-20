$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$BinDir = Join-Path $ProjectRoot "bin"
New-Item -ItemType Directory -Force -Path $BinDir | Out-Null

$Compiler = "g++"
$Flags = @("-std=c++17", "-O3", "-Wall", "-Wextra", "-Werror", "-I$ProjectRoot\include")

$SrcFiles = @(Get-ChildItem -Path (Join-Path $ProjectRoot "src") -Filter "*.cpp" | ForEach-Object { $_.FullName })
$LibSrcFiles = @($SrcFiles | Where-Object { (Split-Path $_ -Leaf) -ne "main.cpp" })

$AppOut = Join-Path $BinDir "ilcde.exe"
$TestOut = Join-Path $BinDir "ilcde_tests.exe"

Write-Host "[BUILD] Compiling ilcde.exe..."
$AppArgs = @($Flags) + $SrcFiles + @("-o", $AppOut)
& $Compiler @AppArgs
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build ilcde.exe (exit code $LASTEXITCODE)"
}

$TestSrc = Join-Path $ProjectRoot "tests\test_ds.cpp"
Write-Host "[BUILD] Compiling ilcde_tests.exe..."
$TestArgs = @($Flags) + $LibSrcFiles + @($TestSrc, "-o", $TestOut)
& $Compiler @TestArgs
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build ilcde_tests.exe (exit code $LASTEXITCODE)"
}

Write-Host "[BUILD] Success: $AppOut and $TestOut"
