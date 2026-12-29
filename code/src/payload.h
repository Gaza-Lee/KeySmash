#ifndef KEYSMASH_PAYLOAD_H
#define KEYSMASH_PAYLOAD_H

#include <stddef.h>

/* Result codes for payload_ensure_extracted(). */
#define PAYLOAD_PRESENT 0
#define PAYLOAD_ERROR (-1)
#define PAYLOAD_ABSENT 1

/*
 * Make sure the built-in sound packs are available in packs_dir.
 *
 * Release executables ("make release") carry the bundled packs appended after
 * the ELF image. When packs_dir is missing or empty, this unpacks them there
 * once. When packs_dir was filled by an older release executable, it is
 * refreshed. Directories filled by "make install" or by hand are left alone.
 * Returns PAYLOAD_PRESENT when packs_dir is ready for use, PAYLOAD_ABSENT
 * when this executable has no embedded payload, or PAYLOAD_ERROR with error
 * filled in.
 */
int payload_ensure_extracted(const char *packs_dir, char *error, size_t error_size);

#endif
