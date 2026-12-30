@echo off
rem Release build of the mod and the offline tests (from Temp/build90.bat, 2026-12-30; clipdump added).
cd /d "D:\Work\modding\RockstarEditorVI"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 (echo VCVARS_FAILED & exit /b 1)
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" --build build --config Release --target RockstarEditor selftest exportsim clipdump
echo EXITCODE=%ERRORLEVEL%
