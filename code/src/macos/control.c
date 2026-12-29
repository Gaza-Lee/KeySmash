/* macOS control backend: like Linux, a locked PID file is the single
 * instance lock and Unix signals carry reload/volume/stop requests, but
 * login autostart is a LaunchAgent plist in ~/Library/LaunchAgents and
 * runtime files live in the per-user $TMPDIR. Background instances are
 * forked children reporting through a pipe (macOS has no pipe2, so the
 * descriptor is made close-on-exec by hand). */

#include "control.h"

#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t quit_requested;
static volatile sig_atomic_t reload_requested;
static volatile sig_atomic_t volume_requested;

#define STARTUP_MESSAGE_SIZE 512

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

static void on_quit_signal(int signal_number)
{
    (void)signal_number;
    quit_requested = 1;
}

static void on_reload_signal(int signal_number)
{
    (void)signal_number;
    reload_requested = 1;
}

static void on_volume_signal(int signal_number)
{
    (void)signal_number;
    volume_requested = 1;
}

int control_install_handlers(char *error, size_t error_size)
{
    struct sigaction action;

    (void)error;
    (void)error_size;
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_quit_signal;
    sigemptyset(&action.sa_mask);
    quit_requested = 0;
    (void)sigaction(SIGINT, &action, NULL);
    (void)sigaction(SIGTERM, &action, NULL);
    action.sa_handler = on_reload_signal;
    reload_requested = 0;
    (void)sigaction(SIGUSR1, &action, NULL);
    action.sa_handler = on_volume_signal;
    volume_requested = 0;
    (void)sigaction(SIGWINCH, &action, NULL);
    return 0;
}

int control_startup_fd(void)
{
    return -1;
}

int control_poll_requests(int timeout_ms, ControlRequest *request, char *error,
                          size_t error_size)
{
    (void)timeout_ms;
    (void)error;
    (void)error_size;
    if (quit_requested) {
        quit_requested = 0;
        *request = CONTROL_REQUEST_QUIT;
    } else if (reload_requested) {
        reload_requested = 0;
        *request = CONTROL_REQUEST_RELOAD;
    } else if (volume_requested) {
        volume_requested = 0;
        *request = CONTROL_REQUEST_VOLUME;
    } else {
        *request = CONTROL_REQUEST_NONE;
    }
    return 0;
}

static int pid_file_path(char *path, size_t size)
{
    char directory[KEYSMASH_PATH_MAX];

    if (platform_runtime_dir(directory, sizeof(directory)) != 0) {
        return -1;
    }
    return snprintf(path, size, "%s/keysmash-%ld.pid", directory, (long)getuid()) <
                   (int)size
               ? 0
               : -1;
}

static unsigned long read_pid(int fd)
{
    char buffer[64];
    ssize_t bytes = pread(fd, buffer, sizeof(buffer) - 1, 0);
    char *end;
    long value;

    if (bytes <= 0) {
        return 0;
    }
    buffer[bytes] = '\0';
    errno = 0;
    value = strtol(buffer, &end, 10);
    if (errno != 0 || end == buffer || value <= 0) {
        return 0;
    }
    return (unsigned long)value;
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

void *control_lock(char *error, size_t error_size)
{
    char path[KEYSMASH_PATH_MAX];
    char pid_text[64];
    int fd = open_pid_file(path, sizeof(path), error, error_size);
    int length;

    if (fd < 0) {
        return NULL;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int lock_error = errno;
        unsigned long pid = read_pid(fd);

        if (lock_error == EWOULDBLOCK || lock_error == EAGAIN) {
            if (pid > 0) {
                set_error(error, error_size, "keysmash is already running (pid %lu)",
                          pid);
            } else {
                set_error(error, error_size, "keysmash is already running");
            }
        } else {
            set_error(error, error_size, "Cannot lock runtime file: %s", strerror(errno));
        }
        (void)close(fd);
        return NULL;
    }
    length = snprintf(pid_text, sizeof(pid_text), "%ld\n", (long)getpid());
    if (pwrite(fd, pid_text, (size_t)length, 0) != length) {
        set_error(error, error_size, "Cannot write runtime file: %s", strerror(errno));
        (void)close(fd);
        return NULL;
    }
    return (void *)(intptr_t)fd;
}

void control_release(void *lock)
{
    if (lock != NULL) {
        (void)close((int)(intptr_t)lock);
    }
}

ControlState control_status(unsigned long *pid, char *error, size_t error_size)
{
    char path[KEYSMASH_PATH_MAX];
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
    char path[KEYSMASH_PATH_MAX];
    int fd = open_pid_file(path, sizeof(path), error, error_size);
    unsigned long pid;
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
    if (pid == 0) {
        set_error(error, error_size, "The running instance has an invalid PID");
        (void)close(fd);
        return -1;
    }
    if (kill((pid_t)pid, SIGTERM) != 0 && errno != ESRCH) {
        set_error(error, error_size, "Cannot stop pid %lu: %s", pid, strerror(errno));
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
    unsigned long pid = 0;
    ControlState state;

    *was_running = 0;
    state = control_status(&pid, error, error_size);
    if (state == CONTROL_ERROR) {
        return -1;
    }
    if (state != CONTROL_RUNNING) {
        return 0;
    }
    if (kill((pid_t)pid, signal_number) != 0) {
        if (errno == ESRCH) {
            return 0;
        }
        set_error(error, error_size, "Cannot signal running keysmash (pid %lu): %s", pid,
                  strerror(errno));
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
    char copy[KEYSMASH_PATH_MAX];
    char *cursor;

    if (strlen(path) >= sizeof(copy)) {
        set_error(error, error_size, "Autostart path is too long");
        return -1;
    }
    strcpy(copy, path);
    for (cursor = copy + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (platform_mkdir(copy) < 0) {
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
    const char *home;

    if (override != NULL && *override != '\0') {
        return snprintf(path, size, "%s", override) < (int)size ? 0 : -1;
    }
    home = getenv("HOME");
    if (home == NULL || *home == '\0') {
        return -1;
    }
    return snprintf(path, size, "%s/Library/LaunchAgents/com.keysmash.keysmash.plist",
                    home) < (int)size
               ? 0
               : -1;
}

static void write_plist_text(FILE *file, const char *text)
{
    const unsigned char *cursor = (const unsigned char *)text;

    for (; *cursor != '\0'; ++cursor) {
        switch (*cursor) {
        case '&':
            (void)fputs("&amp;", file);
            break;
        case '<':
            (void)fputs("&lt;", file);
            break;
        case '>':
            (void)fputs("&gt;", file);
            break;
        default:
            (void)fputc(*cursor, file);
            break;
        }
    }
}

static int write_autostart_file(const char *path, char *error, size_t error_size)
{
    char executable[KEYSMASH_PATH_MAX];
    FILE *file;

    if (platform_self_path(executable, sizeof(executable)) != 0) {
        set_error(error, error_size, "Cannot determine the keysmash executable path");
        return -1;
    }
    if (mkdir_parents(path, error, error_size) != 0) {
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        set_error(error, error_size, "Cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    (void)fputs(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\""
        " \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>Label</key>\n"
        "    <string>com.keysmash.keysmash</string>\n"
        "    <key>ProgramArguments</key>\n"
        "    <array>\n"
        "        <string>",
        file);
    write_plist_text(file, executable);
    (void)fputs(
        "</string>\n"
        "        <string>start</string>\n"
        "    </array>\n"
        "    <key>RunAtLoad</key>\n"
        "    <true/>\n"
        "</dict>\n"
        "</plist>\n",
        file);
    if (fclose(file) != 0) {
        set_error(error, error_size, "Cannot finish writing %s", path);
        return -1;
    }
    return 0;
}

int control_autostart(int enable, char *error, size_t error_size)
{
    char path[KEYSMASH_PATH_MAX];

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

void control_remove_program(void)
{
    char executable[KEYSMASH_PATH_MAX];
    const char *home = getenv("HOME");
    /* Conventional install locations in the order install.sh and Mac users
     * actually use: ~/.local/bin (the installer), ~/bin, /usr/local/bin. */
    const char *const home_dirs[2] = {"/.local/bin", "/bin"};
    const char *const system_dirs[1] = {"/usr/local/bin"};
    size_t i;

    if (platform_self_path(executable, sizeof(executable)) != 0) {
        (void)printf("No installed program to remove.\n");
        return;
    }
    if (home == NULL || *home == '\0') {
        (void)printf("No installed program to remove (running from %s)\n", executable);
        return;
    }
    for (i = 0; i < sizeof(home_dirs) / sizeof(home_dirs[0]); ++i) {
        char install_dir[KEYSMASH_PATH_MAX];
        size_t dir_length;

        if (snprintf(install_dir, sizeof(install_dir), "%s%s", home, home_dirs[i]) >=
            (int)sizeof(install_dir)) {
            continue;
        }
        dir_length = strlen(install_dir);
        if (strncmp(executable, install_dir, dir_length) == 0 &&
            executable[dir_length] == '/' && executable[dir_length + 1] != '\0') {
            if (unlink(executable) == 0) {
                (void)printf("Removed the program (%s)\n", executable);
            } else {
                (void)fprintf(stderr, "keysmash: cannot remove %s: %s\n", executable,
                              strerror(errno));
            }
            return;
        }
    }
    for (i = 0; i < sizeof(system_dirs) / sizeof(system_dirs[0]); ++i) {
        size_t dir_length = strlen(system_dirs[i]);

        if (strncmp(executable, system_dirs[i], dir_length) == 0 &&
            executable[dir_length] == '/' && executable[dir_length + 1] != '\0') {
            if (unlink(executable) == 0) {
                (void)printf("Removed the program (%s)\n", executable);
            } else {
                (void)fprintf(stderr, "keysmash: cannot remove %s: %s\n", executable,
                              strerror(errno));
            }
            return;
        }
    }
    /* Not running from a conventional location; remove an installed copy if
     * one exists, otherwise leave source-tree builds alone. */
    for (i = 0; i < sizeof(home_dirs) / sizeof(home_dirs[0]); ++i) {
        char install_path[KEYSMASH_PATH_MAX];

        if (snprintf(install_path, sizeof(install_path), "%s%s/keysmash", home,
                     home_dirs[i]) >= (int)sizeof(install_path)) {
            continue;
        }
        if (access(install_path, F_OK) == 0) {
            if (unlink(install_path) == 0) {
                (void)printf("Removed the program (%s)\n", install_path);
            } else {
                (void)fprintf(stderr, "keysmash: cannot remove %s: %s\n", install_path,
                              strerror(errno));
            }
            return;
        }
    }
    (void)printf("No installed program to remove (running from %s)\n", executable);
}

/* Forks a detached child that runs the foreground entry point and reports
 * "OK ..." or "ERR ..." back through a pipe (made by pipe(), since macOS
 * has no pipe2). */
int control_spawn_background(const char *pack_dir, ControlForeground run, void *userdata,
                             char *error, size_t error_size)
{
    unsigned long existing = 0;
    ControlState state = control_status(&existing, error, error_size);
    int descriptors[2];
    pid_t child;

    if (state == CONTROL_ERROR) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return -1;
    }
    if (state == CONTROL_RUNNING) {
        (void)printf("keysmash is already running (pid %lu)\n", existing);
        return 0;
    }
    if (pipe(descriptors) != 0) {
        (void)fprintf(stderr, "keysmash: cannot create startup pipe: %s\n",
                      strerror(errno));
        return -1;
    }
    (void)fcntl(descriptors[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(descriptors[1], F_SETFD, FD_CLOEXEC);
    child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "keysmash: cannot fork: %s\n", strerror(errno));
        (void)close(descriptors[0]);
        (void)close(descriptors[1]);
        return -1;
    }
    if (child == 0) {
        int null_fd;
        int result;

        (void)close(descriptors[0]);
        /* Clear the close-on-exec flag on the reporting descriptor so it
         * survives exec of nothing (we run in-process) but not any future
         * exec by the program below. */
        (void)fcntl(descriptors[1], F_SETFD, 0);
        if (setsid() < 0) {
            char message[128];

            (void)snprintf(message, sizeof(message), "ERR Cannot detach: %s\n",
                           strerror(errno));
            (void)write(descriptors[1], message, strlen(message));
            _exit(1);
        }
        null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null_fd >= 0) {
            (void)dup2(null_fd, STDIN_FILENO);
            (void)dup2(null_fd, STDOUT_FILENO);
            (void)dup2(null_fd, STDERR_FILENO);
            if (null_fd > STDERR_FILENO) {
                (void)close(null_fd);
            }
        }
        result = run(pack_dir, 0, descriptors[1], userdata);
        free((char *)pack_dir);
        _exit(result == 0 ? 0 : 1);
    }

    (void)close(descriptors[1]);
    {
        char message[STARTUP_MESSAGE_SIZE];
        size_t used = 0;
        int status = 0;

        while (used + 1 < sizeof(message)) {
            ssize_t bytes = read(descriptors[0], message + used,
                                 sizeof(message) - used - 1);
            if (bytes < 0 && errno == EINTR) {
                continue;
            }
            if (bytes <= 0) {
                break;
            }
            used += (size_t)bytes;
            if (memchr(message, '\n', used) != NULL) {
                break;
            }
        }
        message[used] = '\0';
        (void)close(descriptors[0]);
        message[strcspn(message, "\r\n")] = '\0';
        if (strncmp(message, "OK ", 3) == 0) {
            (void)printf("keysmash started (pid %ld)\n%s\n", (long)child, message + 3);
            return 0;
        }
        if (strncmp(message, "ERR ", 4) == 0) {
            (void)fprintf(stderr, "keysmash: %s\n", message + 4);
        } else {
            (void)fprintf(stderr, "keysmash: background process exited during startup\n");
        }
        (void)waitpid(child, &status, 0);
        return -1;
    }
}
