@echo off
rem Offline tests (from Temp/test90.bat, 2026-12-30).
cd /d "D:\Work\modding\RockstarEditorVI"
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" --test-dir build -C Release --output-on-failure
echo EXITCODE=%ERRORLEVEL%
