@echo off
rem Build lalu replay semua rekaman dengan beberapa nilai parameter (minFaceWidth, tau).
rem Hasil: data\results\<klip>_hasil_<tag>_<waktu>.csv ; log: data\analysis\sweep_log.txt
cd /d "%~dp0..\.."
if not exist data\analysis mkdir data\analysis
del /q data\analysis\sweep_done.txt 2>nul
cmake --build --preset release > data\analysis\sweep_log.txt 2>&1
if errorlevel 1 (echo BUILD GAGAL> data\analysis\sweep_done.txt & exit /b 1)
for %%W in (0 40 60 80 100) do call :run %%W 0.40 w%%W
call :run 60 0.35 w60_t35
call :run 80 0.35 w80_t35
echo selesai> data\analysis\sweep_done.txt
exit /b 0
:run
set FACE_MIN_FACE_WIDTH=%1
set FACE_TAU=%2
set FACE_RESULT_TAG=%3
echo === %3 >> data\analysis\sweep_log.txt
build\windows-x64\Release\FaceRuntime.exe replay data\recordings >> data\analysis\sweep_log.txt 2>&1
echo %3 >> data\analysis\sweep_progress.txt
exit /b 0
