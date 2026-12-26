CC ?= gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -D__USE_MINGW_ANSI_STDIO=1 -Isrc
LDLIBS ?= -lwinhttp -lshell32 -luser32
LDFLAGS ?= -municode
SOURCES = src/json.c src/http.c src/translator.c src/ui.c src/main.c

.PHONY: all clean test

all: lingua.exe

lingua.exe: $(SOURCES) src/json.h src/http.h src/translator.h src/ui.h
	$(CC) $(CFLAGS) $(SOURCES) -o lingua.exe $(LDFLAGS) $(LDLIBS)

test: lingua.exe
	.\lingua.exe --self-test

clean:
	del /Q lingua.exe 2>NUL
