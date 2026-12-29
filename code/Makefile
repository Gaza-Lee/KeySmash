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

OBJECTS = src/main.o src/audio.o src/pack.o src/library.o src/payload.o src/input.o src/control.o third_party/miniaudio.o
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
all: keysmash
install: _install_real
else
all:
	+@sh tools/progress-make.sh "$(MAKE)" _all_real
install:
	+@sh tools/progress-make.sh "$(MAKE)" _install_real
endif

.PHONY: all clean strip test test-input test-live install uninstall release release-local \
	_all_real _install_real _install_prepare _install_binary _install_docs

_all_real: keysmash
	$(call runstep,Build complete,true)

keysmash: $(OBJECTS)
	$(call runstep,Linking keysmash,$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS))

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

tests/test_library: tests/test_library.o src/library.o src/payload.o src/audio.o src/pack.o third_party/miniaudio.o
	$(call runstep,Linking tests/test_library,$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS))

tools/mkpayload: tools/mkpayload.c
	$(call runstep,Building tools/mkpayload,$(CC) -O2 -std=c11 -Wall -Wextra -D_POSIX_C_SOURCE=200809L -o $@ tools/mkpayload.c)

test: keysmash tests/test_config tests/test_library tools/mkpayload
	$(Q)./tests/test_config
	$(Q)./tests/test_library
	$(Q)./tests/test_cli.sh
	$(Q)./tests/test_payload.sh
	$(Q)./keysmash version

# Self-contained release executables for every supported architecture
# (needs Docker). release-local builds only for this machine into dist/.
release: tools/mkpayload
	$(Q)sh tools/release.sh

release-local: keysmash tools/mkpayload
	$(Q)sh tools/release.sh --local

tests/test_input: tests/test_input.o src/input.o
	$(call runstep,Linking tests/test_input,$(CC) $(LDFLAGS) -o $@ $^ -ldl)

test-input: tests/test_input
	$(Q)./tests/test_input

# Optional: requires a working audio device and X11/evdev keyboard input.
test-live: keysmash
	$(Q)./tests/test_live.sh

strip: keysmash
	$(Q)strip --strip-unneeded keysmash

_install_prepare: keysmash
	$(call runstep,Preparing install directories,rm -rf "$(DESTDIR)$(PREFIX)/share/keysmash/packs" "$(DESTDIR)$(PREFIX)/share/keysmash/pack")

_install_binary: _install_prepare
	$(call runstep,Installing keysmash binary,install -s -Dm755 keysmash "$(DESTDIR)$(PREFIX)/bin/keysmash")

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
	rm -f keysmash tools/mkpayload tests/test_config tests/test_library tests/test_input $(OBJECTS) $(DEPS)
	rm -f tests/test_config.o tests/test_library.o tests/test_input.o $(TEST_DEPS)
	rm -rf tests/tmp_* tests/runtime tests/autostart tests/stage tests/sanitize tests/keysmash_sanitize tests/*.log dist

-include $(DEPS) $(TEST_DEPS)
