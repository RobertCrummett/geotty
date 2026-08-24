# scintilla build script.
#
# Finds the MSVC toolchain, imports its environment, then configures and
# builds with CMake + Ninja.  CMakeLists.txt is the single source of truth for
# sources and flags; this script only deals with locating the compiler, which
# is the one thing CMake cannot do for you on Windows.
#
#   .\build.ps1                 configure + build (Release)
#   .\build.ps1 -Config Debug   debug build
#   .\build.ps1 -Test           build, then run the unit tests
#   .\build.ps1 -Clean          delete the build directory first
#   .\build.ps1 -Gcc            build with MinGW gcc instead of cl.exe

[CmdletBinding()]
param(
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$Config = "Release",
    [switch]$Test,
    [switch]$Clean,
    [switch]$Gcc,
    [switch]$Asan
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$buildDir = if ($Asan) { "build-asan" } elseif ($Gcc) { "build-gcc" } else { "build" }

function Import-MsvcEnvironment {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "vswhere.exe not found. Install the Visual Studio C++ build tools."
    }

    $install = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    if (-not $install) {
        throw "No Visual Studio installation with the C++ toolset was found."
    }

    $vcvars = Join-Path $install "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found under $install" }

    # Run the batch file in a child cmd and copy the resulting environment
    # back: there is no supported way to source a .bat into PowerShell.
    & cmd /c "call `"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') {
            Set-Item -Path "env:$($matches[1])" -Value $matches[2]
        }
    }
    Write-Host "toolchain: $install" -ForegroundColor DarkGray
}

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

$cmakeArgs = @("-S", ".", "-B", $buildDir, "-DCMAKE_BUILD_TYPE=$Config")
if ($Asan) { $cmakeArgs += "-DSCINTILLA_ASAN=ON" }

if ($Gcc) {
    # Note: PowerShell variable names are case-insensitive, so this must not
    # be called $gcc -- that is the same variable as the -Gcc switch.
    $gccPath = (Get-Command gcc -ErrorAction SilentlyContinue).Source
    if (-not $gccPath) { throw "gcc not found on PATH." }
    # Ninja ships inside Visual Studio; borrow it rather than requiring make.
    Import-MsvcEnvironment
    $cmakeArgs += @("-G", "Ninja", "-DCMAKE_C_COMPILER=$gccPath")
} else {
    Import-MsvcEnvironment
    $cmakeArgs += @("-G", "Ninja")
}

& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }

& cmake --build $buildDir --config $Config
if ($LASTEXITCODE -ne 0) { throw "build failed" }

Write-Host "ok -> $buildDir/" -ForegroundColor Green

if ($Test) {
    & "./$buildDir/tests.exe"
    if ($LASTEXITCODE -ne 0) { throw "tests failed" }
}
