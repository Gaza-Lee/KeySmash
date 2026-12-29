#include "control.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void set_error(char *error, size_t size, const char *format, ...)
{
    va_list args;

    if (error == NULL || size == 0) {
        return;
    }
    va_start(args, format);
    (void)vsnprintf(error, size, format, args);
    va_end(args);
}

static int pid_file_path(char *path, size_t size)
{
    const char *directory = getenv("KEYSMASH_RUNTIME_DIR");

    if (directory == NULL || *directory == '\0') {
        directory = getenv("XDG_RUNTIME_DIR");
    }
    if (directory == NULL || *directory == '\0') {
        directory = "/tmp";
    }
    return snprintf(path, size, "%s/keysmash-%ld.pid", directory, (long)getuid()) <
                   (int)size
               ? 0
               : -1;
}

static pid_t read_pid(int fd)
{
    char buffer[64];
    ssize_t bytes = pread(fd, buffer, sizeof(buffer) - 1, 0);
    char *end;
    long value;

    if (bytes <= 0) {
        return -1;
    }
    buffer[bytes] = '\0';
    errno = 0;
    value = strtol(buffer, &end, 10);
    if (errno != 0 || end == buffer || value <= 0) {
        return -1;
    }
    return (pid_t)value;
}

static int open_pid_file(char *path, size_t path_size, char *error, size_t error_size)
{
    int fd;

    if (pid_file_path(path, path_size) != 0) {
        set_error(error, error_size, "Runtime directory path is too long");
        return -1;
    }
    fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        set_error(error, error_size, "Cannot open runtime file %s: %s", path,
                  strerror(errno));
    }
    return fd;
}

int control_lock(char *error, size_t error_size)
{
    char path[4096];
    char pid_text[64];
    int fd = open_pid_file(path, sizeof(path), error, error_size);
    int length;

    if (fd < 0) {
        return -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int lock_error = errno;
        pid_t pid = read_pid(fd);
        if (lock_error == EWOULDBLOCK || lock_error == EAGAIN) {
            if (pid > 0) {
                set_error(error, error_size, "keysmash is already running (pid %ld)",
                          (long)pid);
            } else {
                set_error(error, error_size, "keysmash is already running");
            }
        } else {
            set_error(error, error_size, "Cannot lock runtime file: %s", strerror(errno));
        }
        (void)close(fd);
        return -1;
    }
    length = snprintf(pid_text, sizeof(pid_text), "%ld\n", (long)getpid());
    if (pwrite(fd, pid_text, (size_t)length, 0) != length) {
        set_error(error, error_size, "Cannot write runtime file: %s", strerror(errno));
        (void)close(fd);
        return -1;
    }
    return fd;
}

ControlState control_status(pid_t *pid, char *error, size_t error_size)
{
    char path[4096];
    int fd = open_pid_file(path, sizeof(path), error, error_size);
    int lock_result;

    if (fd < 0) {
        return CONTROL_ERROR;
    }
    lock_result = flock(fd, LOCK_EX | LOCK_NB);
    if (lock_result == 0) {
        (void)close(fd);
        return CONTROL_STOPPED;
    }
    if (errno != EWOULDBLOCK && errno != EAGAIN) {
        set_error(error, error_size, "Cannot inspect runtime file: %s", strerror(errno));
        (void)close(fd);
        return CONTROL_ERROR;
    }
    *pid = read_pid(fd);
    (void)close(fd);
    return CONTROL_RUNNING;
}

int control_stop(char *error, size_t error_size)
{
    char path[4096];
    int fd = open_pid_file(path, sizeof(path), error, error_size);
    pid_t pid;
    int attempt;

    if (fd < 0) {
        return -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        (void)close(fd);
        return 1;
    }
    if (errno != EWOULDBLOCK && errno != EAGAIN) {
        set_error(error, error_size, "Cannot lock runtime file: %s", strerror(errno));
        (void)close(fd);
        return -1;
    }
    pid = read_pid(fd);
    if (pid <= 0) {
        set_error(error, error_size, "The running instance has an invalid PID");
        (void)close(fd);
        return -1;
    }
    if (kill(pid, SIGTERM) != 0 && errno != ESRCH) {
        set_error(error, error_size, "Cannot stop pid %ld: %s", (long)pid,
                  strerror(errno));
        (void)close(fd);
        return -1;
    }

    for (attempt = 0; attempt < 500; ++attempt) {
        struct timespec delay = {0, 10000000L};

        if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
            (void)close(fd);
            return 0;
        }
        if (errno != EWOULDBLOCK && errno != EAGAIN) {
            break;
        }
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {
        }
    }
    set_error(error, error_size, "keysmash did not stop within five seconds");
    (void)close(fd);
    return -1;
}

static int signal_running(int signal_number, int *was_running, char *error,
                          size_t error_size)
{
    pid_t pid = -1;
    ControlState state;

    *was_running = 0;
    state = control_status(&pid, error, error_size);
    if (state == CONTROL_ERROR) {
        return -1;
    }
    if (state != CONTROL_RUNNING) {
        return 0;
    }
    if (kill(pid, signal_number) != 0) {
        if (errno == ESRCH) {
            return 0;
        }
        set_error(error, error_size, "Cannot signal running keysmash (pid %ld): %s",
                  (long)pid, strerror(errno));
        return -1;
    }
    *was_running = 1;
    return 0;
}

int control_request_reload(int *was_running, char *error, size_t error_size)
{
    return signal_running(SIGUSR1, was_running, error, error_size);
}

int control_request_volume(int *was_running, char *error, size_t error_size)
{
    /* SIGWINCH defaults to ignored, so older instances stay alive and simply
       do not apply the new volume until restarted. */
    return signal_running(SIGWINCH, was_running, error, error_size);
}

static int mkdir_parents(const char *path, char *error, size_t error_size)
{
    char copy[4096];
    char *cursor;

    if (strlen(path) >= sizeof(copy)) {
        set_error(error, error_size, "Autostart path is too long");
        return -1;
    }
    strcpy(copy, path);
    for (cursor = copy + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                set_error(error, error_size, "Cannot create %s: %s", copy,
                          strerror(errno));
                return -1;
            }
            *cursor = '/';
        }
    }
    return 0;
}

static int autostart_path(char *path, size_t size)
{
    const char *override = getenv("KEYSMASH_AUTOSTART_FILE");
    const char *config_home;
    const char *home;

    if (override != NULL && *override != '\0') {
        return snprintf(path, size, "%s", override) < (int)size ? 0 : -1;
    }
    config_home = getenv("XDG_CONFIG_HOME");
    if (config_home != NULL && *config_home != '\0') {
        return snprintf(path, size, "%s/autostart/keysmash.desktop", config_home) <
                       (int)size
                   ? 0
                   : -1;
    }
    home = getenv("HOME");
    if (home == NULL || *home == '\0') {
        return -1;
    }
    return snprintf(path, size, "%s/.config/autostart/keysmash.desktop", home) <
                   (int)size
               ? 0
               : -1;
}

static int write_autostart_file(const char *path, char *error, size_t error_size)
{
    char executable[4096];
    ssize_t length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    int fd;
    FILE *file;
    const char *cursor;

    if (length <= 0 || (size_t)length >= sizeof(executable) - 1) {
        set_error(error, error_size, "Cannot determine the keysmash executable path");
        return -1;
    }
    executable[length] = '\0';
    if (mkdir_parents(path, error, error_size) != 0) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        set_error(error, error_size, "Cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    file = fdopen(fd, "w");
    if (file == NULL) {
        set_error(error, error_size, "Cannot open autostart file: %s", strerror(errno));
        (void)close(fd);
        return -1;
    }
    (void)fprintf(file,
                  "[Desktop Entry]\n"
                  "Type=Application\n"
                  "Name=Keysmash\n"
                  "Comment=Lightweight keyboard typing sounds\n"
                  "Exec=\"");
    for (cursor = executable; *cursor != '\0'; ++cursor) {
        if (*cursor == '\\' || *cursor == '"' || *cursor == '`' || *cursor == '$') {
            (void)fputc('\\', file);
        }
        (void)fputc(*cursor, file);
    }
    (void)fprintf(file,
                  "\" start\n"
                  "Terminal=false\n"
                  "NoDisplay=true\n"
                  "X-GNOME-Autostart-enabled=true\n");
    if (fclose(file) != 0) {
        set_error(error, error_size, "Cannot finish writing %s", path);
        return -1;
    }
    return 0;
}

int control_autostart(int enable, char *error, size_t error_size)
{
    char path[4096];

    if (autostart_path(path, sizeof(path)) != 0) {
        set_error(error, error_size, "Cannot determine the autostart file path");
        return -1;
    }
    if (enable) {
        return write_autostart_file(path, error, error_size);
    }
    if (unlink(path) != 0 && errno != ENOENT) {
        set_error(error, error_size, "Cannot remove %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}
