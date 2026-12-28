# dcboard - a task board with a clock for the terminal
CC       ?= gcc
PREFIX   ?= /usr/local
CPPFLAGS += -D_GNU_SOURCE -Isrc
STD      := -std=c17
WARN     := -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wno-format-nonliteral

SRC      := $(wildcard src/*.c)
HDR      := $(wildcard src/*.h) Makefile
LIB_SRC  := $(filter-out src/main.c,$(SRC))

OPT             ?= -O2
RELEASE_CFLAGS  := $(STD) $(OPT) -flto=auto -s $(WARN) -D_FORTIFY_SOURCE=2 \
                   -ffunction-sections -fdata-sections
RELEASE_LDFLAGS := -flto=auto -s -Wl,--gc-sections -Wl,--as-needed

DEBUG_CFLAGS    := $(STD) -O1 -g3 $(WARN) -fsanitize=address,undefined \
                   -fno-sanitize-recover=undefined -fno-omit-frame-pointer \
                   -ftrivial-auto-var-init=pattern # a value that was not set is seen
DEBUG_LDFLAGS   := -fsanitize=address,undefined

.PHONY: all debug static test test-unit test-cli test-release test-clock test-crash test-many test-ui fuzz bench \
        clean install uninstall

all: dcboard

dcboard: $(SRC) $(HDR)
	$(CC) $(CPPFLAGS) $(RELEASE_CFLAGS) $(CFLAGS) $(SRC) -o $@ $(RELEASE_LDFLAGS) $(LDFLAGS)

static: dcboard-static
dcboard-static: $(SRC) $(HDR)
	$(CC) $(CPPFLAGS) $(RELEASE_CFLAGS) $(SRC) -o $@ $(RELEASE_LDFLAGS) -static

debug: dcboard-debug
dcboard-debug: $(SRC) $(HDR)
	$(CC) $(CPPFLAGS) $(DEBUG_CFLAGS) $(SRC) -o $@ $(DEBUG_LDFLAGS)

# -DDCB_TEST compiles in the faults of store.c
dcboard-test: $(SRC) $(HDR)
	$(CC) $(CPPFLAGS) -DDCB_TEST $(DEBUG_CFLAGS) $(SRC) -o $@ $(DEBUG_LDFLAGS)

build/unit: $(LIB_SRC) $(HDR) tests/unit.c
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(DEBUG_CFLAGS) $(LIB_SRC) tests/unit.c -o $@ $(DEBUG_LDFLAGS)

build/fuzz: $(LIB_SRC) $(HDR) tests/fuzz.c
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(DEBUG_CFLAGS) $(LIB_SRC) tests/fuzz.c -o $@ $(DEBUG_LDFLAGS)

# The groups do not depend on each other: make -j8 test
test: test-unit test-cli test-release test-clock test-crash test-many test-ui fuzz

test-unit: build/unit
	./build/unit
test-cli: dcboard-test
	sh tests/cli.sh ./dcboard-test
# as the optimizer makes what is installed, but the test gives the time
build/release: $(SRC) $(HDR)
	@mkdir -p build
	$(CC) $(CPPFLAGS) -DDCB_TEST $(RELEASE_CFLAGS) $(SRC) -o $@ $(RELEASE_LDFLAGS)
test-release: build/release
	sh tests/cli.sh build/release
	sh tests/clock.sh build/release
	python3 tests/ui.py build/release keys
	python3 tests/ui.py build/release times
	python3 tests/ui.py build/release look
	python3 tests/ui.py build/release first
	python3 tests/ui.py build/release today
test-clock: dcboard-test
	sh tests/clock.sh ./dcboard-test
test-crash: crash-1 crash-2 crash-3 crash-4 crash-5 crash-6 crash-7 \
            crash-8 crash-9 crash-10
crash-%: dcboard-test
	sh tests/crash.sh ./dcboard-test $*
test-many: dcboard-test
	sh tests/many.sh ./dcboard-test
test-ui: ui-keys ui-times ui-look ui-today ui-first ui-crash-0 ui-crash-1 ui-crash-2 ui-random-1 ui-random-2 ui-random-3
ui-keys ui-times ui-look ui-today ui-first: ui-%: dcboard-test
	python3 tests/ui.py ./dcboard-test $*
ui-crash-%: dcboard-test
	python3 tests/ui.py ./dcboard-test crash $*
ui-random-%: dcboard-test
	python3 tests/ui.py ./dcboard-test random $*
fuzz: build/fuzz
	./build/fuzz $(FUZZ_ARGS)

bench: dcboard
	python3 tests/bench.py ./dcboard

install: dcboard
	install -D -m 0755 dcboard $(DESTDIR)$(PREFIX)/bin/dcboard
	install -D -m 0644 dcboard.1 $(DESTDIR)$(PREFIX)/share/man/man1/dcboard.1

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/dcboard $(DESTDIR)$(PREFIX)/share/man/man1/dcboard.1

clean:
	rm -rf dcboard dcboard-debug dcboard-test dcboard-static build
