# geotty build script.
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
#   .\build.ps1 -Standalone     no runtime DLLs; copies the viewer to dist\

[CmdletBinding()]
param(
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$Config = "Release",
    [switch]$Test,
    [switch]$Clean,
    [switch]$Gcc,
    [switch]$Asan,
    [switch]$Standalone
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$buildDir = if ($Asan) { "build-asan" }
           elseif ($Gcc) { "build-gcc" }
           elseif ($Standalone) { "build-standalone" }
           else { "build" }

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

# A build directory that was configured somewhere else.
#
# CMake writes the absolute source and build paths into CMakeCache.txt, so
# moving or renaming the checkout makes every later configure fail with
#
#   CMake Error: The current CMakeCache.txt directory .../geotty/build/CMakeCache.txt
#   is different than the directory .../its-old-path/build where CMakeCache.txt was
#   created.
#
# which is four lines about a cache file in answer to `.\build.ps1`, and says
# nothing about what to do.  Renaming this project's own directory is how it
# was met, and it is met the same way by a copy, a move, or a drive letter
# that changed -- none of which is a mistake, and all of which have one
# answer: the cache is stale, throw it away.  Done here rather than left to
# -Clean, because a stale cache is not a thing anybody can be expected to
# diagnose from CMake's wording.
$cache = Join-Path $buildDir "CMakeCache.txt"
if (Test-Path $cache) {
    $home_ = (Select-String -Path $cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$' |
              Select-Object -First 1)
    if ($home_) {
        $was = $home_.Matches[0].Groups[1].Value
        if ((Resolve-Path $PSScriptRoot).Path.TrimEnd('\') -ne
            ($was -replace '/', '\').TrimEnd('\')) {
            Write-Host "$buildDir was configured for $was -- reconfiguring" `
                       -ForegroundColor Yellow
            Remove-Item -Recurse -Force $buildDir
        }
    }
}

$cmakeArgs = @("-S", ".", "-B", $buildDir, "-DCMAKE_BUILD_TYPE=$Config")
if ($Asan) { $cmakeArgs += "-DGTY_ASAN=ON" }
# Its own directory, so the working build keeps its object files and the
# checks keep measuring the runtime everybody actually runs.
if ($Standalone) { $cmakeArgs += "-DGTY_STATIC_CRT=ON" }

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

# A binary that is being used while it is being rebuilt.
#
# A running geotty.exe holds its own image open, so the link fails with "LNK1104:
# cannot open file geotty.exe" and the build stops -- which means nobody can look
# at a dataset while the program that draws it is being worked on.  That is a
# poor arrangement for a tool whose whole point is looking at datasets.
#
# Windows will not delete a running image.  It will rename one: the running
# program keeps the file it already opened, under whatever name, and the name
# it was using comes free for the next link.  So the only question is whether
# the file is locked, and the way to ask is to try to open it exclusively.
#
# This is not hot reloading and does not pretend to be.  Reloading a running
# program means splitting it into pieces that can be swapped, which for a
# statically linked C program means DLLs and an architecture built around
# them -- against the point of a self-contained executable.  What somebody
# actually wants when they ask for it is to keep using the program while it
# is rebuilt, and that is what this gives: the next `geotty` picks up the change,
# and the one already open carries on undisturbed.
foreach ($name in @("geotty.exe", "tests.exe", "gtybench.exe", "passthru.exe",
                    "termcheck.exe", "mkraster.exe")) {
    $exe = Join-Path $buildDir $name
    if (-not (Test-Path $exe)) { continue }
    try {
        # Opened with no sharing: this throws if anything else has it.
        $fs = [IO.File]::Open((Resolve-Path $exe), "Open", "ReadWrite", "None")
        $fs.Close()
    } catch {
        $aside = "$exe.inuse-" + (Get-Random -Maximum 100000)
        try {
            Move-Item -LiteralPath $exe -Destination $aside -ErrorAction Stop
            Write-Host "$name is in use; moved aside so the link can proceed" -ForegroundColor Yellow
        } catch {
            Write-Host "$name is in use and could not be moved aside" -ForegroundColor Red
        }
    }
}

# Tidy the ones whose programs have since exited.  Left alone if still held.
Get-ChildItem -Path $buildDir -Filter "*.inuse-*" -ErrorAction SilentlyContinue |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -ErrorAction SilentlyContinue }

& cmake --build $buildDir --config $Config
if ($LASTEXITCODE -ne 0) { throw "build failed" }

Write-Host "ok -> $buildDir/" -ForegroundColor Green

# The one directory that is safe to put on a PATH.
#
# build-standalone holds seven executables and six of them have no business
# being global: `passthru`, `interrupt` and `termcheck` are names a shell
# would hand to whoever typed them.  So the standalone build ends by copying
# the viewer, alone, into dist\ -- and the instruction "add dist to PATH" is
# then true without a caveat attached to it.
#
# It was done by hand for a while, which is why the copy is here: a directory
# somebody has to remember to refresh is a directory that ships last week's
# program, and the failure is silent because an old geotty still runs.
if ($Standalone) {
    $null = New-Item -ItemType Directory -Force dist
    $out = "dist\geotty.exe"
    # Same reason as above: a running geotty holds its image open.  Renaming the
    # old one frees the name and leaves the running copy alone.
    if (Test-Path $out) {
        try {
            $fs = [IO.File]::Open((Resolve-Path $out), "Open", "ReadWrite", "None")
            $fs.Close()
        } catch {
            Move-Item -LiteralPath $out -Destination "$out.inuse-$(Get-Random -Maximum 100000)" `
                      -ErrorAction SilentlyContinue
        }
    }
    Get-ChildItem -Path dist -Filter "*.inuse-*" -ErrorAction SilentlyContinue |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName -ErrorAction SilentlyContinue }
    Copy-Item "$buildDir\geotty.exe" $out -Force
    Write-Host "ok -> $out, the only thing in that directory" -ForegroundColor Green
    Write-Host ('  on PATH for this shell:  $env:PATH = "{0};$env:PATH"' -f (Resolve-Path dist)) -ForegroundColor DarkGray
    Write-Host '  and for good:             see "Putting it on a PATH" in docs\GUIDE.md' -ForegroundColor DarkGray
}

if ($Test) {
    & "./$buildDir/tests.exe"
    if ($LASTEXITCODE -ne 0) { throw "tests failed" }
}
