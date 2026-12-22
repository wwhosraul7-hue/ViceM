@echo off
rem tools\build.cmd <ViceHook folder>: builds vimp-server, vimp-bot and vimp.asi.
setlocal
set "ROOT=%~dp0.."
set "VH=%~1"
if "%VH%"=="" set "VH=C:\vicehook"
pushd "%ROOT%" || exit /b 1
cargo build --release || goto :fail
cargo test --release -q || goto :fail
cmake -S client -B build\client -A x64 -DVICEHOOK_DIR="%VH%" || goto :fail
rem /MP: cl.exe compiles a project's files side by side; --parallel builds lua54 and opus side by side.
set "CL=/MP"
cmake --build build\client --config Release --parallel || goto :fail
set "CL="
set "SDK="
for /f %%s in ('dotnet --list-sdks 2^>nul') do set "SDK=%%s"
if defined SDK (dotnet build dotnet\CitizenFX.Core.Server -c Release -nologo -v q -o target\release\cs || goto :fail)
echo.
echo Built: target\release\vimp-server.exe, target\release\vimp-bot.exe, build\client\Release\vimp.asi
popd
exit /b 0
:fail
echo BUILD FAILED
popd
exit /b 1
