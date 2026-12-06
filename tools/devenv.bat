@echo off
rem Runs a bash command line with Visual Studio's x64 build tools and LLVM's clang-cl on PATH, for tools/build_a2ae.sh:
rem   tools\devenv.bat "tools/build_a2ae.sh live-release"
rem Visual Studio 2022 or later with "Desktop development with C++" (which brings CMake and Ninja too) is found by
rem vswhere. LLVM is taken from %ProgramFiles%\LLVM\bin unless LLVM_BIN names its bin folder, and bash from Git for
rem Windows in %ProgramFiles%\Git unless GIT_BASH names bash.exe. EXTRA_PATH, if set, goes in front of PATH (another
rem CMake or Ninja, say).
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo devenv.bat: no Visual Studio with the C++ x64 tools found 1>&2
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not defined LLVM_BIN set "LLVM_BIN=%ProgramFiles%\LLVM\bin"
if not defined GIT_BASH set "GIT_BASH=%ProgramFiles%\Git\bin\bash.exe"
set "PATH=%LLVM_BIN%;%PATH%"
if defined EXTRA_PATH set "PATH=%EXTRA_PATH%;%PATH%"
"%GIT_BASH%" -c %*
