echo off
cls
echo:  

rem Find the exact location of python3.exe
set "BASE_DIR=%LOCALAPPDATA%\Arduino15\packages\ch32-community\tools\pqt-python3"
set "PYTHON_EXE="

for /d %%D in ("%BASE_DIR%\*") do (
    if exist "%%D\python3.exe" (
        set "PYTHON_EXE=%%D\python3.exe"
    )
)

rem Run python3 makeboards.py
if defined PYTHON_EXE (
   rem echo Running "%PYTHON_EXE%" "%~dp0makeboards.py"
    "%PYTHON_EXE%" "%~dp0makeboards.py"
    if errorlevel 1 exit /b 1
) else (
    echo Error: python3.exe not found in %BASE_DIR%
    exit /b 1
)


rem Prompt to close the Arduino IDE (to have no locked files when clearing the cache)
echo First close your Arduino IDE so we can clear the IDE cache. Then hit ENTER to continue.
echo:  
pause

echo Clearing IDE cache at %APPDATA%\arduino-ide ...
rmdir /S /Q "%APPDATA%\arduino-ide" > nul

echo:  
echo Now hit ENTER and restart your Arduino IDE to see the new boards.txt in action.

pause