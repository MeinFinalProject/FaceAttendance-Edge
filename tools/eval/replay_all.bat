@echo off
rem Replay semua rekaman dengan galeri saat ini; log ke data\analysis\replay_log.txt
cd /d "%~dp0..\.."
if not exist data\analysis mkdir data\analysis
del /q data\analysis\replay_done.txt 2>nul
build\windows-x64\Release\FaceRuntime.exe replay data\recordings > data\analysis\replay_log.txt 2>&1
echo exit=%errorlevel% > data\analysis\replay_done.txt
