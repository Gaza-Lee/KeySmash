# keysmash: one native executable per OS, built from OS-grouped sources.
#
#   make                       build ./keysmash for this machine's OS
#   make test                  run the test suite (Linux/macOS hosts)
#   make install               install to $(PREFIX) (defaults to ~/.local)
#   make release               Linux release executables (Docker, old glibc)
#   make release-windows       Windows .exe releases (mingw-w64 cross build)
#   make release-macos         macOS release executables (run on a Mac)
#
# Cross builds from Linux: make KEYSMASH_OS=windows CROSS=x86_64-w64-mingw32-
# On Windows hosts use MSYS2/mingw32-make with KEYSMASH_OS=windows.
#
# Objects are compiled into build/$(KEYSMASH_OS)/ so several platforms can be
# built from one tree without stepping on each other.

CC ?= cc
PREFIX ?= $(HOME)/.local
HOSTCC ?= cc

# --- platform selection ------------------------------------------------------
UNAME_S := $(shell uname -s 2>/dev/null || echo Unknown)
ifeq ($(UNAME_S),Linux)
  DEFAULT_OS := linux
else ifeq ($(UNAME_S),Darwin)
  DEFAULT_OS := macos
else ifeq ($(findstring MINGW,$(UNAME_S)),MINGW)
  DEFAULT_OS := windows
else ifeq ($(findstring MSYS,$(UNAME_S)),MSYS)
  DEFAULT_OS := windows
else
  DEFAULT_OS := linux
endif

KEYSMASH_OS ?= $(DEFAULT_OS)
ifdef CROSS
  ifeq ($(findstring w64-mingw32,$(CROSS)),w64-mingw32)
    KEYSMASH_OS := windows
  endif
endif

BUILDDIR = build/$(KEYSMASH_OS)

# The mingw driver appends .exe to extension-less outputs, so the Windows
# binary simply is keysmash.exe; Linux and macOS use the plain name.
ifeq ($(KEYSMASH_OS),windows)
  BINARY := keysmash.exe
else
  BINARY := keysmash
endif
CPPFLAGS += -DNDEBUG
CPPFLAGS += -Isrc -Isrc/common -Ithird_party -Ithird_party/x11
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wformat=2
CFLAGS += -Werror=implicit-function-declaration -fstack-protector-strong
CFLAGS += -ffunction-sections -fdata-sections
CFLAGS += -fno-ident

COMMON_SOURCES = src/main.c src/common/audio.c src/common/pack.c \
	src/common/library.c src/common/payload.c
BACKEND = src/$(KEYSMASH_OS)
BACKEND_SOURCES = $(BACKEND)/platform.c $(BACKEND)/input.c $(BACKEND)/control.c

ifeq ($(KEYSMASH_OS),linux)
  CPPFLAGS += -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L -D_FILE_OFFSET_BITS=64
  CFLAGS += -flto=auto -fPIE -fno-asynchronous-unwind-tables -fno-unwind-tables
  LDFLAGS += -flto=auto -pie -Wl,--gc-sections -Wl,-z,relro,-z,now
  LDFLAGS += -Wl,-z,noseparate-code
  LDLIBS += -lpthread -lm -ldl
  TESTS_AVAILABLE := 1
else ifeq ($(KEYSMASH_OS),macos)
  # Apple clang (unlike GCC) uses plain -flto; -flto=auto is a GCC spelling.
  # ld -x strips local symbols at link time, so the ad-hoc code signature the
  # linker writes for arm64 stays valid.
  CPPFLAGS += -D_DARWIN_C_SOURCE
  CFLAGS += -flto
  LDFLAGS += -flto -Wl,-dead_strip -Wl,-x
  LDLIBS += -framework CoreFoundation -framework CoreGraphics -framework Carbon
  LDLIBS += -framework CoreAudio -framework AudioToolbox
  TESTS_AVAILABLE := 1
else ifeq ($(KEYSMASH_OS),windows)
  # mingw-w64; CROSS can be x86_64-w64-mingw32- or i686-w64-mingw32-
  ifdef CROSS
    CC := $(CROSS)gcc
    WINDRES := $(CROSS)windres
    STRIP_TOOL := $(CROSS)strip
  else
    WINDRES := windres
    STRIP_TOOL := strip
  endif
  CPPFLAGS += -D_WIN32_WINNT=0x0601
  CFLAGS += -flto=auto -std=gnu11
  LDFLAGS += -flto=auto -static -Wl,--gc-sections
  LDLIBS += -lole32 -lwinmm -ladvapi32
  RESOURCE_OBJECT = $(BUILDDIR)/windows/keysmash_res.o
else
  $(error unsupported KEYSMASH_OS "$(KEYSMASH_OS)"; use linux, macos, or windows)
endif

OBJECTS = $(COMMON_SOURCES:src/%.c=$(BUILDDIR)/%.o) \
	$(BACKEND_SOURCES:src/%.c=$(BUILDDIR)/%.o) \
	$(BUILDDIR)/third_party/miniaudio.o $(RESOURCE_OBJECT)
DEPS = $(OBJECTS:.o=.d)
TEST_DEPS = $(BUILDDIR)/tests/test_config.d $(BUILDDIR)/tests/test_library.d \
	$(BUILDDIR)/tests/test_input.d
PACKS = oreo red topre asmr-cream deep-thock velvet-deep wooden-keys

ifeq ($(V),1)
Q =
define runstep
$(2)
endef
else
Q = @
define runstep
@sh tools/run-step.sh "$(1)" -- $(2)
endef
endif

ifeq ($(V),1)
all: $(BINARY)
install: _install_real
else
all:
	+@sh tools/progress-make.sh "$(MAKE)" _all_real
install:
	+@sh tools/progress-make.sh "$(MAKE)" _install_real
endif

.PHONY: all clean strip test test-input test-live install uninstall \
	release release-local release-windows release-macos release-all \
	_all_real _install_real _install_prepare _install_binary _install_docs

_all_real: $(BINARY)
	$(call runstep,Build complete,true)

$(BINARY): $(OBJECTS)
	$(call runstep,Linking $(BINARY) ($(KEYSMASH_OS)),$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS))

# Keep the real-time mixer at -O3; most other code favors smaller size.
$(BUILDDIR)/common/audio.o: CFLAGS += -O3
$(BUILDDIR)/third_party/miniaudio.o: CFLAGS = -Os -DNDEBUG -std=c99 -w -fPIE $(if $(filter macos,$(KEYSMASH_OS)),-flto,-flto=auto) \
	-ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -fno-ident
$(BUILDDIR)/third_party/miniaudio.o: third_party/miniaudio.h third_party/stb_vorbis.c

$(BUILDDIR)/windows/keysmash_res.o: src/windows/keysmash.rc src/windows/keysmash.manifest
	$(call runstep,Compiling $<,$(WINDRES) -I src/windows -O coff -o $@ $<)

$(BUILDDIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(call runstep,Compiling $<,$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<)

$(BUILDDIR)/third_party/miniaudio.o: third_party/miniaudio.c
	@mkdir -p $(dir $@)
	$(call runstep,Compiling $<,$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<)

$(BUILDDIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(call runstep,Compiling $<,$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<)

$(BUILDDIR)/tests/test_config: $(BUILDDIR)/tests/test_config.o $(BUILDDIR)/common/pack.o
	$(call runstep,Linking test_config,$(CC) $(LDFLAGS) -o $@ $^ -lm)

$(BUILDDIR)/tests/test_library: $(BUILDDIR)/tests/test_library.o \
	$(BUILDDIR)/common/library.o $(BUILDDIR)/common/payload.o \
	$(BUILDDIR)/common/audio.o $(BUILDDIR)/common/pack.o \
	$(BUILDDIR)/$(DEFAULT_OS)/platform.o $(BUILDDIR)/third_party/miniaudio.o
	$(call runstep,Linking test_library,$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS))

tools/mkpayload: tools/mkpayload.c
	$(call runstep,Building tools/mkpayload,$(HOSTCC) -O2 -std=c11 -Wall -Wextra -D_POSIX_C_SOURCE=200809L -o $@ tools/mkpayload.c)

ifeq ($(TESTS_AVAILABLE),1)

test: $(BINARY) $(BUILDDIR)/tests/test_config $(BUILDDIR)/tests/test_library tools/mkpayload
	$(Q)$(BUILDDIR)/tests/test_config
	$(Q)$(BUILDDIR)/tests/test_library
	$(Q)./tests/test_cli.sh
	$(Q)./tests/test_payload.sh
	$(Q)./keysmash version

$(BUILDDIR)/tests/test_input: $(BUILDDIR)/tests/test_input.o $(BUILDDIR)/linux/input.o
	$(call runstep,Linking test_input,$(CC) $(LDFLAGS) -o $@ $^ -ldl)

test-input: $(BUILDDIR)/tests/test_input
	$(Q)$(BUILDDIR)/tests/test_input

else

test:
	@echo "make test: the host test suite runs on Linux and macOS; for Windows use tools/test-windows.sh"
	@exit 1

test-input:
	@echo "make test-input: X11 input injection is a Linux-only test"
	@exit 1

endif

# Optional: requires a working audio device and X11/evdev keyboard input.
test-live: $(BINARY)
	$(Q)./tests/test_live.sh

# Self-contained release executables for every supported architecture.
# Linux needs Docker (old-glibc images); Windows cross-builds with mingw-w64
# from any Linux host; macOS must run on a Mac (Apple toolchain).
release: tools/mkpayload
	$(Q)sh tools/release.sh

release-local: keysmash tools/mkpayload
	$(Q)sh tools/release.sh --local

release-windows: tools/mkpayload
	$(Q)sh tools/release-windows.sh

release-macos: tools/mkpayload
	$(Q)sh tools/release-macos.sh

release-all: release release-windows
	$(Q)echo "release-all: macOS executables are built on a Mac with 'make release-macos'"

strip: $(BINARY)
ifeq ($(KEYSMASH_OS),windows)
	$(Q)$(STRIP_TOOL) --strip-unneeded $(BINARY)
else ifeq ($(KEYSMASH_OS),macos)
	$(Q)strip -x $(BINARY)
else
	$(Q)strip --strip-unneeded $(BINARY)
endif

_install_prepare: $(BINARY)
	$(call runstep,Preparing install directories,rm -rf "$(DESTDIR)$(PREFIX)/share/keysmash/packs" "$(DESTDIR)$(PREFIX)/share/keysmash/pack")

_install_binary: _install_prepare
	$(call runstep,Installing keysmash binary,install -s -Dm755 $(BINARY) "$(DESTDIR)$(PREFIX)/bin/keysmash")

_install_docs: _install_prepare
	$(call runstep,Installing pack documentation,install -Dm644 ../packs/README.md "$(DESTDIR)$(PREFIX)/share/keysmash/packs/README.md")

_install_pack_%: _install_prepare
	$(call runstep,Installing pack $*,sh -c 'install -d "$(DESTDIR)$(PREFIX)/share/keysmash/packs/$*"; for file in "../packs/$*"/*; do [ -f "$$file" ] || continue; install -m644 "$$file" "$(DESTDIR)$(PREFIX)/share/keysmash/packs/$*/" || exit 1; done')

_install_real: _install_binary _install_docs $(addprefix _install_pack_,$(PACKS))
	$(call runstep,Installed keysmash successfully,true)

# User-imported sounds in share/keysmash/sounds and selection config are kept.
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/keysmash
	rm -rf $(DESTDIR)$(PREFIX)/share/keysmash/pack $(DESTDIR)$(PREFIX)/share/keysmash/packs
	rmdir $(DESTDIR)$(PREFIX)/share/keysmash 2>/dev/null || true

clean:
	rm -f keysmash keysmash.exe tools/mkpayload
	rm -rf build tests/tmp_* tests/runtime tests/autostart tests/stage tests/sanitize \
		tests/keysmash_sanitize tests/*.log dist tools/mingw-dist

-include $(DEPS) $(TEST_DEPS)
