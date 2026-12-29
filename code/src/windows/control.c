/* Windows control backend.
 *
 * The single-instance lock is a named mutex; "keysmash stop/select/volume"
 * talk to a running instance through three named auto-reset events (stop,
 * reload, volume). Ctrl+C arrives through a console control handler that
 * sets the same stop event. Autostart is a registry Run value, background
 * instances are DETACHED_PROCESS children reporting "OK ..." through their
 * stdout pipe, and the PID shown by "status" comes from a file in %TEMP%. */

#include "control.h"

#include "platform.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winreg.h>

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STARTUP_MESSAGE_SIZE 512
#define EVENT_COUNT 3

static const char *const RUN_KEY =
    "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char *const AUTOSTART_VALUE = "keysmash";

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

/* Named kernel objects live in the per-login-session Local namespace, so
 * separate users on one machine each get their own keysmash. */
static const wchar_t *mutex_name(void)
{
    return L"Local\\keysmash.lock";
}

static const wchar_t *event_name(int index)
{
    static const wchar_t *const names[EVENT_COUNT] = {
        L"Local\\keysmash.stop", L"Local\\keysmash.reload", L"Local\\keysmash.volume"
    };
    return names[index];
}

/* The events other processes signal. Creating an existing named event opens
 * it, so both the running instance and CLI commands can call this. */
static HANDLE control_events[EVENT_COUNT];
static int control_events_ready;

static int open_control_events(char *error, size_t error_size)
{
    int i;

    for (i = 0; i < EVENT_COUNT; ++i) {
        if (control_events[i] == NULL) {
            control_events[i] = CreateEventW(NULL, FALSE, FALSE, event_name(i));
            if (control_events[i] == NULL) {
                set_error(error, error_size, "Cannot open the keysmash control channel: "
                                             "error %lu", GetLastError());
                return -1;
            }
        }
    }
    control_events_ready = 1;
    return 0;
}

static BOOL WINAPI console_handler(DWORD event_type)
{
    switch (event_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        if (control_events_ready && control_events[0] != NULL) {
            SetEvent(control_events[0]);
        }
        return TRUE;
    default:
        return FALSE;
    }
}

int control_install_handlers(char *error, size_t error_size)
{
    if (open_control_events(error, error_size) != 0) {
        return -1;
    }
    if (SetConsoleCtrlHandler(console_handler, TRUE) == 0) {
        set_error(error, error_size, "Cannot install the Ctrl+C handler: error %lu",
                  GetLastError());
        return -1;
    }
    return 0;
}

int control_startup_fd(void)
{
    HANDLE output;
    int fd;

    if (GetConsoleWindow() != NULL) {
        /* A real terminal is attached; report normally, not through stdout. */
        return -1;
    }
    output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output == NULL || output == INVALID_HANDLE_VALUE) {
        return -1;
    }
    fd = _open_osfhandle((intptr_t)output, 0);
    return fd < 0 ? -1 : fd;
}

int control_poll_requests(int timeout_ms, ControlRequest *request, char *error,
                          size_t error_size)
{
    DWORD result;

    *request = CONTROL_REQUEST_NONE;
    if (!control_events_ready &&
        open_control_events(error, error_size) != 0) {
        return -1;
    }
    result = WaitForMultipleObjects(EVENT_COUNT, control_events, FALSE,
                                    timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms);
    if (result == WAIT_FAILED) {
        set_error(error, error_size, "Cannot wait for keysmash control events: error %lu",
                  GetLastError());
        return -1;
    }
    if (result < WAIT_OBJECT_0 + EVENT_COUNT) {
        switch (result) {
        case WAIT_OBJECT_0:
            *request = CONTROL_REQUEST_QUIT;
            break;
        case WAIT_OBJECT_0 + 1:
            *request = CONTROL_REQUEST_RELOAD;
            break;
        default:
            *request = CONTROL_REQUEST_VOLUME;
            break;
        }
    }
    return 0;
}

static int pid_file_path(char *path, size_t size)
{
    char directory[KEYSMASH_PATH_MAX];

    if (platform_runtime_dir(directory, sizeof(directory)) != 0) {
        return -1;
    }
    return snprintf(path, size, "%s/keysmash.pid", directory) < (int)size ? 0 : -1;
}

static unsigned long read_pid_file(void)
{
    char path[KEYSMASH_PATH_MAX];
    FILE *file;
    unsigned long pid = 0;

    if (pid_file_path(path, sizeof(path)) != 0) {
        return 0;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    if (fscanf(file, "%lu", &pid) != 1 || pid == 0) {
        pid = 0;
    }
    (void)fclose(file);
    return pid;
}

static int write_pid_file(void)
{
    char path[KEYSMASH_PATH_MAX];
    char parent[KEYSMASH_PATH_MAX];
    char *cursor;
    FILE *file;

    if (pid_file_path(path, sizeof(path)) != 0) {
        return -1;
    }
    /* The runtime directory may not exist yet (custom KEYSMASH_RUNTIME_DIR
     * or a fresh %TEMP%); create it piece by piece. */
    (void)snprintf(parent, sizeof(parent), "%s", path);
    for (cursor = parent + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/' || *cursor == '\\') {
            char separator = *cursor;

            *cursor = '\0';
            (void)platform_mkdir(parent);
            *cursor = separator;
        }
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        return -1;
    }
    (void)fprintf(file, "%lu\n", (unsigned long)GetCurrentProcessId());
    (void)fclose(file);
    return 0;
}

void *control_lock(char *error, size_t error_size)
{
    HANDLE mutex;
    DWORD state;

    if (open_control_events(error, error_size) != 0) {
        return NULL;
    }
    mutex = CreateMutexW(NULL, FALSE, mutex_name());
    if (mutex == NULL) {
        set_error(error, error_size, "Cannot create the keysmash lock: error %lu",
                  GetLastError());
        return NULL;
    }
    state = WaitForSingleObject(mutex, 0);
    if (state == WAIT_TIMEOUT) {
        unsigned long pid = read_pid_file();

        if (pid > 0) {
            set_error(error, error_size, "keysmash is already running (pid %lu)", pid);
        } else {
            set_error(error, error_size, "keysmash is already running");
        }
        (void)CloseHandle(mutex);
        return NULL;
    }
    if (state != WAIT_OBJECT_0 && state != WAIT_ABANDONED_0) {
        set_error(error, error_size, "Cannot lock keysmash: error %lu", state);
        (void)CloseHandle(mutex);
        return NULL;
    }
    (void)write_pid_file();
    return mutex;
}

void control_release(void *lock)
{
    if (lock != NULL) {
        (void)ReleaseMutex((HANDLE)lock);
        (void)CloseHandle((HANDLE)lock);
    }
}

ControlState control_status(unsigned long *pid, char *error, size_t error_size)
{
    HANDLE mutex;
    DWORD state;

    mutex = OpenMutexW(SYNCHRONIZE, FALSE, mutex_name());
    if (mutex == NULL) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            return CONTROL_STOPPED;
        }
        set_error(error, error_size, "Cannot check the keysmash lock: error %lu",
                  GetLastError());
        return CONTROL_ERROR;
    }
    state = WaitForSingleObject(mutex, 0);
    if (state == WAIT_TIMEOUT) {
        *pid = read_pid_file();
        (void)CloseHandle(mutex);
        return CONTROL_RUNNING;
    }
    /* Acquirable (or abandoned by a crashed owner): nothing is running. */
    if (state == WAIT_OBJECT_0 || state == WAIT_ABANDONED_0) {
        (void)ReleaseMutex(mutex);
        (void)CloseHandle(mutex);
        return CONTROL_STOPPED;
    }
    set_error(error, error_size, "Cannot inspect the keysmash lock: error %lu", state);
    (void)CloseHandle(mutex);
    return CONTROL_ERROR;
}

int control_stop(char *error, size_t error_size)
{
    unsigned long pid = 0;
    ControlState state;
    HANDLE mutex;
    DWORD attempt;

    state = control_status(&pid, error, error_size);
    if (state == CONTROL_ERROR) {
        return -1;
    }
    if (state == CONTROL_STOPPED) {
        return 1;
    }
    if (open_control_events(error, error_size) != 0) {
        return -1;
    }
    if (SetEvent(control_events[0]) == 0) {
        set_error(error, error_size, "Cannot signal the running keysmash: error %lu",
                  GetLastError());
        return -1;
    }
    /* Wait until the instance releases the mutex (about five seconds). */
    for (attempt = 0; attempt < 100; ++attempt) {
        DWORD wait_state;

        mutex = OpenMutexW(SYNCHRONIZE, FALSE, mutex_name());
        if (mutex == NULL) {
            return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : 1;
        }
        wait_state = WaitForSingleObject(mutex, 50);
        if (wait_state == WAIT_OBJECT_0 || wait_state == WAIT_ABANDONED_0) {
            (void)ReleaseMutex(mutex);
            (void)CloseHandle(mutex);
            return 0;
        }
        (void)CloseHandle(mutex);
        if (wait_state != WAIT_TIMEOUT) {
            break;
        }
    }
    set_error(error, error_size, "keysmash did not stop within five seconds");
    return -1;
}

static int signal_event(int index, int *was_running, char *error, size_t error_size)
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
    if (open_control_events(error, error_size) != 0) {
        return -1;
    }
    if (SetEvent(control_events[index]) == 0) {
        set_error(error, error_size, "Cannot signal running keysmash (pid %lu): error %lu",
                  pid, GetLastError());
        return -1;
    }
    *was_running = 1;
    return 0;
}

int control_request_reload(int *was_running, char *error, size_t error_size)
{
    return signal_event(1, was_running, error, error_size);
}

int control_request_volume(int *was_running, char *error, size_t error_size)
{
    return signal_event(2, was_running, error, error_size);
}

int control_autostart(int enable, char *error, size_t error_size)
{
    LONG result;
    HKEY key;

    if (enable) {
        char executable[KEYSMASH_PATH_MAX];
        char value[KEYSMASH_PATH_MAX + 16];

        if (platform_self_path(executable, sizeof(executable)) != 0) {
            set_error(error, error_size, "Cannot determine the keysmash executable path");
            return -1;
        }
        if (snprintf(value, sizeof(value), "\"%s\" start", executable) >=
            (int)sizeof(value)) {
            set_error(error, error_size, "Executable path is too long for autostart");
            return -1;
        }
        result = RegCreateKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, NULL,
                                 REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key,
                                 NULL);
        if (result != ERROR_SUCCESS) {
            set_error(error, error_size, "Cannot open the autostart registry key: error %ld",
                      (long)result);
            return -1;
        }
        result = RegSetValueExA(key, AUTOSTART_VALUE, 0, REG_SZ,
                                (const BYTE *)value, (DWORD)strlen(value) + 1);
        (void)RegCloseKey(key);
        if (result != ERROR_SUCCESS) {
            set_error(error, error_size, "Cannot write the autostart value: error %ld",
                      (long)result);
            return -1;
        }
        return 0;
    }
    result = RegOpenKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &key);
    if (result != ERROR_SUCCESS) {
        if (result == ERROR_FILE_NOT_FOUND) {
            return 0;
        }
        set_error(error, error_size, "Cannot open the autostart registry key: error %ld",
                  (long)result);
        return -1;
    }
    result = RegDeleteValueA(key, AUTOSTART_VALUE);
    (void)RegCloseKey(key);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
        set_error(error, error_size, "Cannot remove the autostart value: error %ld",
                  (long)result);
        return -1;
    }
    return 0;
}

void control_remove_program(void)
{
    char executable[KEYSMASH_PATH_MAX];

    if (platform_self_path(executable, sizeof(executable)) != 0) {
        (void)printf("No installed program to remove.\n");
        return;
    }
    if (DeleteFileA(executable) != 0) {
        (void)printf("Removed the program (%s)\n", executable);
        return;
    }
    /* The running console process locks its own image; remove it on the
     * next restart instead. */
    if (MoveFileExA(executable, NULL, MOVEFILE_DELAY_UNTIL_REBOOT) != 0) {
        (void)printf("The program is in use; it will be removed at the next restart (%s)\n",
                     executable);
        return;
    }
    (void)fprintf(stderr, "keysmash: cannot remove %s: error %lu\n", executable,
                  GetLastError());
}

/* Spawns a DETACHED_PROCESS child running "<exe> run --pack DIR" whose
 * stdout/stderr is a pipe, and reads the first line it produces: "OK ...",
 * "ERR ...", or an error printed by the child itself. */
int control_spawn_background(const char *pack_dir, ControlForeground run, void *userdata,
                             char *error, size_t error_size)
{
    unsigned long existing = 0;
    ControlState state;
    char executable[KEYSMASH_PATH_MAX];
    char command_line[KEYSMASH_PATH_MAX * 2];
    wchar_t *wide_command = NULL;
    SECURITY_ATTRIBUTES inheritable = {sizeof(SECURITY_ATTRIBUTES), NULL, TRUE};
    HANDLE pipe_read = NULL;
    HANDLE pipe_write = NULL;
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    char message[STARTUP_MESSAGE_SIZE];
    size_t used = 0;
    int result = -1;

    (void)run;
    (void)userdata;
    state = control_status(&existing, error, error_size);
    if (state == CONTROL_ERROR) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return -1;
    }
    if (state == CONTROL_RUNNING) {
        (void)printf("keysmash is already running (pid %lu)\n", existing);
        return 0;
    }
    if (platform_self_path(executable, sizeof(executable)) != 0 ||
        snprintf(command_line, sizeof(command_line), "\"%s\" run --pack \"%s\"",
                 executable, pack_dir) >= (int)sizeof(command_line)) {
        set_error(error, error_size, "Cannot build the background command line");
        return -1;
    }
    {
        int wide_length = MultiByteToWideChar(CP_UTF8, 0, command_line, -1, NULL, 0);

        wide_command = malloc((size_t)wide_length * sizeof(*wide_command));
        if (wide_command == NULL ||
            MultiByteToWideChar(CP_UTF8, 0, command_line, -1, wide_command,
                                wide_length) != wide_length) {
            set_error(error, error_size, "Cannot encode the background command line");
            goto cleanup;
        }
    }
    if (CreatePipe(&pipe_read, &pipe_write, &inheritable, 0) == 0) {
        set_error(error, error_size, "Cannot create the startup pipe: error %lu",
                  GetLastError());
        goto cleanup;
    }
    if (SetHandleInformation(pipe_read, HANDLE_FLAG_INHERIT, 0) == 0) {
        set_error(error, error_size, "Cannot prepare the startup pipe: error %lu",
                  GetLastError());
        goto cleanup;
    }
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = pipe_write;
    startup.hStdOutput = pipe_write;
    startup.hStdError = pipe_write;
    memset(&process, 0, sizeof(process));
    if (CreateProcessW(NULL, wide_command, NULL, NULL, TRUE, DETACHED_PROCESS, NULL,
                       NULL, &startup, &process) == 0) {
        set_error(error, error_size, "Cannot start the background process: error %lu",
                  GetLastError());
        goto cleanup;
    }
    (void)CloseHandle(process.hThread);
    (void)CloseHandle(pipe_write);
    pipe_write = NULL;

    while (used + 1 < sizeof(message)) {
        DWORD bytes = 0;

        if (ReadFile(pipe_read, message + used, sizeof(message) - used - 1, &bytes,
                     NULL) == 0) {
            break;
        }
        if (bytes == 0) {
            break;
        }
        used += (size_t)bytes;
        message[used] = '\0';
        if (memchr(message, '\n', used) != NULL) {
            break;
        }
    }
    message[used] = '\0';
    message[strcspn(message, "\r\n")] = '\0';
    if (strncmp(message, "OK ", 3) == 0) {
        (void)printf("keysmash started (pid %lu)\n%s\n",
                     (unsigned long)process.dwProcessId, message + 3);
        result = 0;
    } else if (strncmp(message, "ERR ", 4) == 0) {
        (void)fprintf(stderr, "keysmash: %s\n", message + 4);
    } else if (strncmp(message, "keysmash: ", 10) == 0) {
        (void)fprintf(stderr, "%s\n", message);
    } else if (message[0] != '\0') {
        (void)fprintf(stderr, "keysmash: %s\n", message);
    } else {
        (void)fprintf(stderr, "keysmash: background process exited during startup\n");
    }
    if (result != 0) {
        (void)WaitForSingleObject(process.hProcess, 5000);
    }
    (void)CloseHandle(process.hProcess);

cleanup:
    free(wide_command);
    if (pipe_write != NULL) {
        (void)CloseHandle(pipe_write);
    }
    if (pipe_read != NULL) {
        (void)CloseHandle(pipe_read);
    }
    return result;
}
