/* Windows platform layer.
 *
 * Paths are UTF-8 and use forward slashes; the embedded application manifest
 * (keysmash.rc) puts the process on the Windows UTF-8 code page, so the ANSI
 * CRT and Win32 functions keysmash uses accept UTF-8 directly. Sounds live
 * under %LOCALAPPDATA%, settings under %APPDATA%, and runtime files in
 * %TEMP%. */

#include "platform.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static int from_environment(const char *name, char *path, size_t size)
{
    const char *value = getenv(name);

    if (value == NULL || *value == '\0') {
        return -1;
    }
    if (snprintf(path, size, "%s", value) >= (int)size) {
        return -1;
    }
    return 0;
}

static int from_windows_environment(const char *name, const char *suffix, char *path,
                                    size_t size)
{
    char base[KEYSMASH_PATH_MAX];
    const char *value = getenv(name);

    if (value != NULL && *value != '\0') {
        (void)snprintf(base, sizeof(base), "%s", value);
    } else if (GetEnvironmentVariableA(name, base, sizeof(base)) == 0 ||
               base[0] == '\0') {
        return -1;
    }
    if (suffix == NULL) {
        return snprintf(path, size, "%s", base) < (int)size ? 0 : -1;
    }
    return snprintf(path, size, "%s%s", base, suffix) < (int)size ? 0 : -1;
}

int platform_self_path(char *path, size_t size)
{
    DWORD length;

    if (size == 0) {
        return -1;
    }
    length = GetModuleFileNameA(NULL, path, (DWORD)size);
    if (length == 0 || length >= (DWORD)size) {
        return -1;
    }
    path[length] = '\0';
    return 0;
}

static int home_under(char *path, size_t size, const char *suffix)
{
    if (from_windows_environment("USERPROFILE", suffix, path, size) != 0) {
        return -1;
    }
    return 0;
}

int platform_data_dir(char *path, size_t size)
{
    if (from_windows_environment("LOCALAPPDATA", "\\keysmash", path, size) == 0) {
        return 0;
    }
    return home_under(path, size, "\\AppData\\Local\\keysmash");
}

int platform_config_dir(char *path, size_t size)
{
    if (from_windows_environment("APPDATA", "\\keysmash", path, size) == 0) {
        return 0;
    }
    return home_under(path, size, "\\AppData\\Roaming\\keysmash");
}

int platform_runtime_dir(char *path, size_t size)
{
    char base[KEYSMASH_PATH_MAX];
    DWORD length;

    if (from_environment("KEYSMASH_RUNTIME_DIR", path, size) == 0) {
        return 0;
    }
    length = GetTempPathA(sizeof(base), base);
    if (length == 0 || length >= sizeof(base)) {
        return -1;
    }
    /* GetTempPathA ends with a separator; strip it for uniform joining. */
    while (length > 0 && (base[length - 1] == '\\' || base[length - 1] == '/')) {
        base[--length] = '\0';
    }
    return snprintf(path, size, "%s", base) < (int)size ? 0 : -1;
}

int platform_home_dir(char *path, size_t size)
{
    return home_under(path, size, "");
}

int platform_mkdir(const char *path)
{
    if (_mkdir(path) == 0) {
        return 0;
    }
    return errno == EEXIST ? 1 : -1;
}

int platform_resolve_path(const char *path, char *output, size_t size)
{
    if (_fullpath(output, path, size) == NULL) {
        return -1;
    }
    return 0;
}

int platform_replace_file(const char *source, const char *destination)
{
    if (MoveFileExA(source, destination, MOVEFILE_REPLACE_EXISTING) != 0) {
        return 0;
    }
    /* Directory moves on the same drive replace nothing but also cannot use
     * MOVEFILE_REPLACE_EXISTING; a plain move is what callers expect then. */
    if (GetLastError() == ERROR_ACCESS_DENIED && MoveFileExA(source, destination, 0) != 0) {
        return 0;
    }
    return -1;
}

int platform_mktemp_dir(char *template_)
{
    size_t length = strlen(template_);
    static unsigned long sequence;
    unsigned long value;
    int attempt;

    if (length < 6 || strcmp(template_ + length - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return -1;
    }
    sequence += 1;
    for (attempt = 0; attempt < 64; ++attempt) {
        value = (unsigned long)GetCurrentProcessId() * 1000003UL + sequence +
                (unsigned long)attempt * 7919UL;
        (void)snprintf(template_ + length - 6, 7, "%06lu", value % 1000000UL);
        if (_mkdir(template_) == 0) {
            return 0;
        }
        if (errno != EEXIST) {
            return -1;
        }
    }
    errno = EEXIST;
    return -1;
}

int platform_pread(int fd, void *buffer, size_t size, long long offset)
{
    ssize_t position = _lseeki64(fd, offset, SEEK_SET);

    if (position < 0) {
        return -1;
    }
    return (int)_read(fd, buffer, (unsigned int)size);
}

void platform_sleep_ms(unsigned int milliseconds)
{
    Sleep(milliseconds);
}
