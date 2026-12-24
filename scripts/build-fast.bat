@echo off
rem The fast translation of the game (docs\building.md, "The fast translation"): builds it in build-fast\ and puts it next to the normal programs as dist\uc_fast.exe.
rem Run build.bat first: dist\ holds the shaders and data both programs use. uc_fast.exe needs a CPU with AVX2 and has no network play: uc.exe stays for that.
rem Low priority as build.bat. UC_LOW_PRIORITY=0 turns it off.
if not defined UC_LOW_PRIORITY (
  set "UC_LOW_PRIORITY=1"
  start "" /b /low /wait cmd /c ""%~f0" %*"
  exit /b
)
setlocal EnableExtensions
for %%i in ("%~dp0..") do set "ROOT=%%~fi"
set "BUILD=%ROOT%\build-fast"
set "GEN=%ROOT%\generated-fast"
set "UC_FAST=1"
call "%ROOT%\scripts\local.bat"
if not defined UC_INSTALL_DIR goto :no_install_var
set "GAME_DOL=%UC_INSTALL_DIR%\game\DATA\sys\main.dol"
if not exist "%GAME_DOL%" goto :no_dol
if not exist "%ROOT%\dist\data" goto :no_dist
call "%ROOT%\scripts\env.bat" || exit /b 1
if not exist "%BUILD%" mkdir "%BUILD%"
echo [1/3] Translator
call :configure || goto :failed
cmake --build "%BUILD%" --target translator || goto :failed
echo [2/3] Translating the game
call "%ROOT%\scripts\translate.bat" || goto :failed
echo [3/3] Building the game
call :configure || goto :failed
cmake --build "%BUILD%" --target uc || goto :failed
copy /y "%BUILD%\game\uc.exe" "%ROOT%\dist\uc_fast.exe" >nul || goto :failed
echo Done: dist\uc_fast.exe
exit /b 0
:configure
cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DUC_THINLTO=ON -DUC_VITA_CODE=ON "-DUC_GENERATED_DIR=%GEN%" --log-level=WARNING
exit /b
:no_install_var
echo ERROR: UC_INSTALL_DIR is not set. Copy local.env.example to local.env and set it to the folder with game\DATA\sys\main.dol (docs\building.md).
exit /b 1
:no_dol
echo ERROR: main.dol not found: %GAME_DOL%
exit /b 1
:no_dist
echo ERROR: dist\data not found: run build.bat first
exit /b 1
:failed
echo ERROR: the fast build failed
exit /b 1
