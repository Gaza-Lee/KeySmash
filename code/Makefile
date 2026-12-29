# keysmash: one native executable per OS, built from OS-grouped sources.
#
#   make                       build ./keysmash for this machine's OS
#   make test                  run the test suite (Linux host)
#   make install               install to $(PREFIX) (defaults to ~/.local)
#   make release               Linux release executables (Docker, old glibc)
#   make release-local         this machine only, into dist/ (no Docker)
#
# The OS is detected from uname; every backend lives in src/<os> behind the
# interfaces in src/common. Objects are compiled into build/$(KEYSMASH_OS)/
# so several platforms can be built from one tree without stepping on each
# other.

CC ?= cc
PREFIX ?= $(HOME)/.local
HOSTCC ?= cc

# --- platform selection ------------------------------------------------------
UNAME_S := $(shell uname -s 2>/dev/null || echo Unknown)
ifeq ($(UNAME_S),Linux)
  DEFAULT_OS := linux
else
  DEFAULT_OS := linux
endif

KEYSMASH_OS ?= $(DEFAULT_OS)

BUILDDIR = build/$(KEYSMASH_OS)
BINARY := keysmash
CPPFLAGS += -DNDEBUG
CPPFLAGS += -Isrc -Isrc/common -Ithird_party -Ithird_party/x11
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wformat=2
CFLAGS += -Werror=implicit-function-declaration -fstack-protector-strong
CFLAGS += -ffunction-sections -fdata-sections -flto=auto
CFLAGS += -fno-ident

COMMON_SOURCES = src/main.c src/common/audio.c src/common/pack.c \
	src/common/library.c src/common/payload.c
BACKEND = src/$(KEYSMASH_OS)
BACKEND_SOURCES = $(BACKEND)/platform.c $(BACKEND)/input.c $(BACKEND)/control.c
# Set by the Windows backend; empty elsewhere.
RESOURCE_OBJECT =

ifeq ($(KEYSMASH_OS),linux)
  CPPFLAGS += -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L -D_FILE_OFFSET_BITS=64
  CFLAGS += -fPIE -fno-asynchronous-unwind-tables -fno-unwind-tables
  LDFLAGS += -flto=auto -pie -Wl,--gc-sections -Wl,-z,relro,-z,now
  LDFLAGS += -Wl,-z,noseparate-code
  LDLIBS += -lpthread -lm -ldl
  TESTS_AVAILABLE := 1
else
  $(error unsupported KEYSMASH_OS "$(KEYSMASH_OS)"; only linux is currently supported)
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
	release release-local \
	_all_real _install_real _install_prepare _install_binary _install_docs

_all_real: $(BINARY)
	$(call runstep,Build complete,true)

$(BINARY): $(OBJECTS)
	$(call runstep,Linking $(BINARY) ($(KEYSMASH_OS)),$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS))

# Keep the real-time mixer at -O3; most other code favors smaller size.
$(BUILDDIR)/common/audio.o: CFLAGS += -O3
$(BUILDDIR)/third_party/miniaudio.o: CFLAGS = -Os -DNDEBUG -std=c99 -w -fPIE -flto=auto \
	-ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -fno-ident
$(BUILDDIR)/third_party/miniaudio.o: third_party/miniaudio.h third_party/stb_vorbis.c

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

endif

# Optional: requires a working audio device and X11/evdev keyboard input.
test-live: $(BINARY)
	$(Q)./tests/test_live.sh

# Self-contained release executables: the program plus every built-in sound
# pack inside one native file (needs Docker; see tools/release.sh).
release: tools/mkpayload
	$(Q)sh tools/release.sh

release-local: keysmash tools/mkpayload
	$(Q)sh tools/release.sh --local

strip: $(BINARY)
	$(Q)strip --strip-unneeded $(BINARY)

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
	rm -f keysmash tools/mkpayload
	rm -rf build tests/tmp_* tests/runtime tests/autostart tests/stage tests/sanitize \
		tests/keysmash_sanitize tests/*.log dist

-include $(DEPS) $(TEST_DEPS)
