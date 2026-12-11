@echo off
setlocal

if "%~1"=="clean" (
    del /Q memsim.exe test_core.exe test_cli.exe 2>nul
    echo Cleaned Windows binaries.
    exit /b 0
)

set CFLAGS=-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wno-format-truncation -O2 -Iinclude

echo Building memsim.exe...
gcc %CFLAGS% src/core/*.c src/cli/*.c -lm -o memsim.exe
if errorlevel 1 exit /b 1

if "%~1"=="test" (
    echo Building and running test_core.exe...
    gcc %CFLAGS% src/core/*.c tests/test_core.c -lm -o test_core.exe
    if errorlevel 1 exit /b 1
    test_core.exe
    if errorlevel 1 exit /b 1

    echo Building and running test_cli.exe...
    gcc %CFLAGS% src/core/*.c src/cli/commands.c src/cli/parser.c src/cli/render.c tests/test_cli.c -lm -o test_cli.exe
    if errorlevel 1 exit /b 1
    test_cli.exe
    if errorlevel 1 exit /b 1
)

exit /b 0
