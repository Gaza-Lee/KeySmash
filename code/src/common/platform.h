#ifndef KEYSMASH_PLATFORM_H
#define KEYSMASH_PLATFORM_H

/*
 * The thin OS abstraction layer.
 *
 * Everything above this header (common/ and main.c) is plain C11; each OS
 * backend in src/linux, src/windows, and src/macos implements these
 * functions plus the input.h and control.h interfaces. All paths are UTF-8
 * with forward slashes on every platform; Windows is built with an embedded
 * manifest that puts the process on the UTF-8 code page.
 */

#include <stddef.h>

/* Longest path any keysmash buffer handles. */
#define KEYSMASH_PATH_MAX 4096

/* Flags that only exist on some platforms; every open() in the portable
 * code ORs these in. On Windows, O_BINARY is essential: without it the CRT
 * translates newline bytes and corrupts audio files and the embedded
 * payload. O_CLOEXEC is irrelevant across a Windows CreateProcess spawn. */
#ifdef _WIN32
#include <fcntl.h>
#define PLAT_BINARY O_BINARY
#define PLAT_CLOEXEC 0
#else
#define PLAT_BINARY 0
#define PLAT_CLOEXEC O_CLOEXEC
#endif

/* Absolute path of the running executable; 0 on success. */
int platform_self_path(char *path, size_t size);

/* Directory for sound packs and imported sounds (the "data" root). */
int platform_data_dir(char *path, size_t size);
/* Directory for the selected sound and volume settings (the "config" root). */
int platform_config_dir(char *path, size_t size);
/* Directory for runtime files such as the PID file. */
int platform_runtime_dir(char *path, size_t size);

/* Home directory; 0 on success. */
int platform_home_dir(char *path, size_t size);

/* mkdir() semantics shared by every backend: 0 created, 1 already exists,
 * -1 error (errno set). */
int platform_mkdir(const char *path);

/* Absolute, normalized copy of path (realpath on POSIX, _fullpath on
 * Windows); 0 on success. Does not require the path to exist on Windows. */
int platform_resolve_path(const char *path, char *output, size_t size);

/* Atomically replace destination with source (rename / MoveFileEx). */
int platform_replace_file(const char *source, const char *destination);

/* mkdtemp(): create a private directory from a "XXXXXX"-suffixed template;
 * the template buffer is rewritten with the final path; 0 on success. */
int platform_mktemp_dir(char *template_);

/* positioned read without moving the file offset (pread / _lseek + _read);
 * returns bytes read or -1. */
int platform_pread(int fd, void *buffer, size_t size, long long offset);

/* Case-insensitive comparisons (strcasecmp/strncasecmp everywhere) and the
 * lstat() name (mingw's CRT does not declare it; remove_tree only needs
 * file-vs-directory, which stat provides). */
#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define lstat stat
#endif

/* Sleep for the given milliseconds. */
void platform_sleep_ms(unsigned int milliseconds);

#endif
