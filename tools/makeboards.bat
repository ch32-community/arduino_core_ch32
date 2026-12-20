echo off
cls

%LOCALAPPDATA%\Arduino15\packages\ch32-community\tools\pqt-python3\1.0.1-base-3a57aed-1\python3.exe makeboards.py

echo "Clearing IDE cache at %APPDATA%\arduino-ide ..."
rmdir -r %APPDATA%\arduino-ide

echo "Now hit ENTER and restart your Arduino IDE to see the new boards.txt in action"

pause