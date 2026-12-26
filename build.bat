@echo off
setlocal

set CC=gcc
set CFLAGS=-std=c11 -O2 -Wall -Wextra -Wpedantic -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -D__USE_MINGW_ANSI_STDIO=1 -Isrc
set SOURCES=src\json.c src\http.c src\translator.c src\ui.c src\main.c

%CC% %CFLAGS% %SOURCES% -o lingua.exe -municode -lwinhttp -lshell32 -luser32
if errorlevel 1 (
    echo.
    echo Build failed.
    exit /b 1
)

echo Built lingua.exe
