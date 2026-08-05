@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" > nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo VCVARS FAILED: %ERRORLEVEL%
    exit /b 1
)

set WindowsSdkDir=C:\Program Files (x86)\Windows Kits\10
set WindowsSDKVersion=10.0.26100.0
set "LIB=%WindowsSdkDir%\Lib\%WindowsSDKVersion%\um\x64;%WindowsSdkDir%\Lib\%WindowsSDKVersion%\ucrt\x64;%LIB%"
set "INCLUDE=%WindowsSdkDir%\Include\%WindowsSDKVersion%\um;%WindowsSdkDir%\Include\%WindowsSDKVersion%\ucrt;%WindowsSdkDir%\Include\%WindowsSDKVersion%\shared;%INCLUDE%"

cd /d E:\mouse
if not exist build mkdir build
cd build

echo Starting cmake configure...
cmake .. -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DCUDA_DIR="C:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v12.6"
if %ERRORLEVEL% NEQ 0 (
    echo CMAKE FAILED: %ERRORLEVEL%
    exit /b 1
)
echo Starting nmake build...
nmake
echo nmake exit code: %ERRORLEVEL%
