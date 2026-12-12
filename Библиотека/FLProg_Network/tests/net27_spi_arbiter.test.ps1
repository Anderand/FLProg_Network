$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$workRoot = Split-Path -Parent $repoRoot
$qaNetRoot = Join-Path $workRoot 'qa-net\net27-spi'
$includeRoot = Join-Path $qaNetRoot 'include'
$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$executable = Join-Path $qaNetRoot 'net27_spi_arbiter.exe'

if (-not (Test-Path -LiteralPath $vcvars)) {
    throw "MSVC environment file not found: $vcvars"
}
New-Item -ItemType Directory -Force -Path $includeRoot | Out-Null
[IO.File]::WriteAllText((Join-Path $includeRoot 'Arduino.h'), "#pragma once`n#include <stdint.h>`n")

$command = 'call "' + $vcvars + '" && cd /d "' + $qaNetRoot + '" && cl /nologo /W4 /WX /EHsc /I"' + $includeRoot +
    '" /I"' + (Join-Path $repoRoot 'src') + '" "' + (Join-Path $PSScriptRoot 'net27_spi_arbiter.cpp') +
    '" "' + (Join-Path $repoRoot 'src\hardware\flprogSpiArbiter.cpp') + '" /Fe:"' + $executable +
    '" && "' + $executable + '"'
& $env:ComSpec /d /s /c $command
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
Write-Output 'NET27_SPI_ARBITER_PASS'
