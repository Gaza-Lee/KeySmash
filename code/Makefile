CC ?= cc
PREFIX ?= $(HOME)/.local

CPPFLAGS += -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L -D_FILE_OFFSET_BITS=64 -DNDEBUG
CPPFLAGS += -Isrc -Ithird_party -Ithird_party/x11
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wformat=2
CFLAGS += -Werror=implicit-function-declaration -fPIE -fstack-protector-strong
CFLAGS += -ffunction-sections -fdata-sections -flto=auto
CFLAGS += -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident
LDFLAGS += -flto=auto -pie -Wl,--gc-sections -Wl,-z,relro,-z,now
LDFLAGS += -Wl,-z,noseparate-code
LDLIBS += -lpthread -lm -ldl

OBJECTS = src/main.o src/audio.o src/pack.o src/library.o src/input.o src/control.o third_party/miniaudio.o
DEPS = $(OBJECTS:.o=.d)
TEST_DEPS = tests/test_config.d tests/test_library.d tests/test_input.d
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
all: keysound
install: _install_real
else
all:
	+@sh tools/progress-make.sh "$(MAKE)" _all_real
install:
	+@sh tools/progress-make.sh "$(MAKE)" _install_real
endif

.PHONY: all clean strip test test-input test-live install uninstall \
	_all_real _install_real _install_prepare _install_binary _install_docs

_all_real: keysound
	$(call runstep,Build complete,true)

keysound: $(OBJECTS)
	$(call runstep,Linking keysound,$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS))

# Keep the real-time mixer at -O3; most other code favors smaller size.
src/audio.o: CFLAGS += -O3
third_party/miniaudio.o: CFLAGS = -Os -DNDEBUG -std=c99 -w -fPIE -flto=auto \
	-ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -fno-ident
third_party/miniaudio.o: third_party/miniaudio.h third_party/stb_vorbis.c

%.o: %.c
	$(call runstep,Compiling $<,$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<)

tests/test_config: tests/test_config.o src/pack.o
	$(call runstep,Linking tests/test_config,$(CC) $(LDFLAGS) -o $@ $^ -lm)

tests/test_library: tests/test_library.o src/library.o src/audio.o src/pack.o third_party/miniaudio.o
	$(call runstep,Linking tests/test_library,$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS))

test: keysound tests/test_config tests/test_library
	$(Q)./tests/test_config
	$(Q)./tests/test_library
	$(Q)./tests/test_cli.sh
	$(Q)./keysound version

tests/test_input: tests/test_input.o src/input.o
	$(call runstep,Linking tests/test_input,$(CC) $(LDFLAGS) -o $@ $^ -ldl)

test-input: tests/test_input
	$(Q)./tests/test_input

# Optional: requires a working audio device and X11/evdev keyboard input.
test-live: keysound
	$(Q)./tests/test_live.sh

strip: keysound
	$(Q)strip --strip-unneeded keysound

_install_prepare: keysound
	$(call runstep,Preparing install directories,rm -rf "$(DESTDIR)$(PREFIX)/share/keysound/packs" "$(DESTDIR)$(PREFIX)/share/keysound/pack")

_install_binary: _install_prepare
	$(call runstep,Installing keysound binary,install -s -Dm755 keysound "$(DESTDIR)$(PREFIX)/bin/keysound")

_install_docs: _install_prepare
	$(call runstep,Installing pack documentation,install -Dm644 ../packs/README.md "$(DESTDIR)$(PREFIX)/share/keysound/packs/README.md")

_install_pack_%: _install_prepare
	$(call runstep,Installing pack $*,sh -c 'install -d "$(DESTDIR)$(PREFIX)/share/keysound/packs/$*"; for file in "../packs/$*"/*; do [ -f "$$file" ] || continue; install -m644 "$$file" "$(DESTDIR)$(PREFIX)/share/keysound/packs/$*/" || exit 1; done')

_install_real: _install_binary _install_docs $(addprefix _install_pack_,$(PACKS))
	$(call runstep,Installed keysound successfully,true)

# User-imported sounds in share/keysound/sounds and selection config are kept.
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/keysound
	rm -rf $(DESTDIR)$(PREFIX)/share/keysound/pack $(DESTDIR)$(PREFIX)/share/keysound/packs
	rmdir $(DESTDIR)$(PREFIX)/share/keysound 2>/dev/null || true

clean:
	rm -f keysound tests/test_config tests/test_library tests/test_input $(OBJECTS) $(DEPS)
	rm -f tests/test_config.o tests/test_library.o tests/test_input.o $(TEST_DEPS)
	rm -rf tests/tmp_* tests/runtime tests/autostart tests/stage tests/sanitize tests/keysound_sanitize tests/*.log

-include $(DEPS) $(TEST_DEPS)
