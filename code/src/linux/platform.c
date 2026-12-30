/* Linux platform layer: paths follow the XDG base-directory spec. */

#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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

int platform_self_path(char *path, size_t size)
{
    ssize_t length = readlink("/proc/self/exe", path, size - 1);

    if (length <= 0 || (size_t)length >= size - 1) {
        return -1;
    }
    path[length] = '\0';
    return 0;
}

static int home_under(char *path, size_t size, const char *suffix)
{
    const char *home = getenv("HOME");

    if (home == NULL || *home == '\0' ||
        snprintf(path, size, "%s%s", home, suffix) >= (int)size) {
        return -1;
    }
    return 0;
}

int platform_data_dir(char *path, size_t size)
{
    const char *data_home = getenv("XDG_DATA_HOME");

    if (data_home != NULL && *data_home != '\0') {
        return snprintf(path, size, "%s/keysmash", data_home) < (int)size ? 0 : -1;
    }
    return home_under(path, size, "/.local/share/keysmash");
}

int platform_config_dir(char *path, size_t size)
{
    const char *config_home = getenv("XDG_CONFIG_HOME");

    if (config_home != NULL && *config_home != '\0') {
        return snprintf(path, size, "%s/keysmash", config_home) < (int)size ? 0 : -1;
    }
    return home_under(path, size, "/.config/keysmash");
}

int platform_runtime_dir(char *path, size_t size)
{
    if (from_environment("KEYSMASH_RUNTIME_DIR", path, size) == 0) {
        return 0;
    }
    if (from_environment("XDG_RUNTIME_DIR", path, size) == 0) {
        return 0;
    }
    return snprintf(path, size, "/tmp") < (int)size ? 0 : -1;
}

int platform_home_dir(char *path, size_t size)
{
    return home_under(path, size, "");
}

int platform_mkdir(const char *path)
{
    if (mkdir(path, 0755) == 0) {
        return 0;
    }
    return errno == EEXIST ? 1 : -1;
}

int platform_resolve_path(const char *path, char *output, size_t size)
{
    char resolved[PATH_MAX];

    if (realpath(path, resolved) == NULL) {
        return -1;
    }
    if (strlen(resolved) >= size) {
        return -1;
    }
    (void)snprintf(output, size, "%s", resolved);
    return 0;
}

int platform_replace_file(const char *source, const char *destination)
{
    return rename(source, destination) == 0 ? 0 : -1;
}

int platform_mktemp_dir(char *template_)
{
    return mkdtemp(template_) != NULL ? 0 : -1;
}

int platform_pread(int fd, void *buffer, size_t size, long long offset)
{
    return (int)pread(fd, buffer, size, (off_t)offset);
}

void platform_sleep_ms(unsigned int milliseconds)
{
    struct timespec remaining = {(time_t)(milliseconds / 1000U),
                                 (long)(milliseconds % 1000U) * 1000000L};

    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) {
    }
}
