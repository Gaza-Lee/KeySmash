#include "audio.h"
#include "control.h"
#include "input.h"
#include "library.h"
#include "pack.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define KEYSMASH_VERSION "2.0.0"
#define STARTUP_MESSAGE_SIZE 512

static volatile sig_atomic_t stop_requested;
static volatile sig_atomic_t reload_requested;
static volatile sig_atomic_t volume_reload_requested;

typedef struct {
    Audio *audio;
} Playback;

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

static void on_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

static void on_reload_signal(int signal_number)
{
    (void)signal_number;
    reload_requested = 1;
}

static void on_volume_signal(int signal_number)
{
    (void)signal_number;
    volume_reload_requested = 1;
}

static void install_signal_handlers(void)
{
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    stop_requested = 0;
    (void)sigaction(SIGINT, &action, NULL);
    (void)sigaction(SIGTERM, &action, NULL);
    action.sa_handler = on_reload_signal;
    reload_requested = 0;
    (void)sigaction(SIGUSR1, &action, NULL);
    action.sa_handler = on_volume_signal;
    volume_reload_requested = 0;
    (void)sigaction(SIGWINCH, &action, NULL);
}

static char *canonical_pack(const char *path)
{
    char resolved[PATH_MAX];
    char config[PATH_MAX];

    if (realpath(path, resolved) == NULL) {
        return NULL;
    }
    if (snprintf(config, sizeof(config), "%s/config.json", resolved) >=
            (int)sizeof(config) ||
        access(config, R_OK) != 0) {
        return NULL;
    }
    return strdup(resolved);
}

static int resolve_selected_pack(char **pack_dir, char *error, size_t error_size)
{
    SoundLibrary *library;
    char selected[SOUND_ID_CAPACITY];
    const SoundEntry *entry;
    char path[4096];
    char *copy;

    *pack_dir = NULL;
    library = malloc(sizeof(*library));
    if (library == NULL) {
        set_error(error, error_size, "Out of memory while loading the sound library");
        return -1;
    }
    if (soundlib_scan(library, error, error_size) != 0 ||
        soundlib_selected_id(library, selected, error, error_size) != 0) {
        free(library);
        return -1;
    }
    entry = soundlib_find_id(library, selected);
    if (entry == NULL) {
        set_error(error, error_size, "Selected sound \"%s\" is not available", selected);
        free(library);
        return -1;
    }
    if (soundlib_pack_path(library, entry, path, sizeof(path), error, error_size) != 0) {
        free(library);
        return -1;
    }
    copy = strdup(path);
    free(library);
    if (copy == NULL) {
        set_error(error, error_size, "Out of memory while resolving the selected sound");
        return -1;
    }
    *pack_dir = copy;
    return 0;
}

static char *resolve_pack(const char *requested, char *error, size_t error_size)
{
    const char *environment = requested;
    char *result;

    if (environment == NULL || *environment == '\0') {
        environment = getenv("KEYSMASH_PACK");
    }
    if (environment != NULL && *environment != '\0') {
        result = canonical_pack(environment);
        if (result == NULL) {
            (void)snprintf(error, error_size,
                           "No readable config.json found in sound pack: %s", environment);
        }
        return result;
    }
    if (resolve_selected_pack(&result, error, error_size) != 0) {
        return NULL;
    }
    {
        char *canonical = canonical_pack(result);
        free(result);
        if (canonical == NULL) {
            (void)snprintf(error, error_size,
                           "Selected sound pack has no readable config.json");
            return NULL;
        }
        return canonical;
    }
}

static int reload_audio(Playback *playback, SoundPack *pack, char **pack_dir,
                        unsigned int *current_volume, char *error, size_t error_size)
{
    char *new_dir = NULL;
    SoundPack *new_pack;
    Audio *new_audio = NULL;
    Audio *restored_audio = NULL;
    char failure[256];
    char restore_error[256];
    unsigned int volume_percent = soundlib_volume_percent();
    int result = 1;

    new_pack = malloc(sizeof(*new_pack));
    if (new_pack == NULL) {
        set_error(error, error_size, "Out of memory while switching sounds");
        return 1;
    }
    if (resolve_selected_pack(&new_dir, error, error_size) != 0 ||
        pack_load(new_pack, new_dir, error, error_size) != 0) {
        goto cleanup;
    }

    audio_close(playback->audio);
    playback->audio = NULL;
    {
        SoundPack previous_pack = *pack;

        *pack = *new_pack;
        if (audio_open(&new_audio, pack, new_dir, volume_percent, error,
                       error_size) != 0) {
            *pack = previous_pack;
            (void)snprintf(failure, sizeof(failure), "%s", error);
            if (audio_open(&restored_audio, pack, *pack_dir, volume_percent,
                           restore_error, sizeof(restore_error)) == 0) {
                playback->audio = restored_audio;
                *current_volume = volume_percent;
                set_error(error, error_size, "%s; keeping the previous sound", failure);
            } else {
                set_error(error, error_size, "%s; could not restore the previous sound: %s",
                          failure, restore_error);
                result = -1;
            }
            goto cleanup;
        }
    }

    playback->audio = new_audio;
    free(*pack_dir);
    *pack_dir = new_dir;
    new_dir = NULL;
    *current_volume = volume_percent;
    result = 0;

cleanup:
    free(new_pack);
    free(new_dir);
    return result;
}

static void send_startup(int fd, const char *status, const char *message)
{
    if (fd >= 0) {
        (void)dprintf(fd, "%s %s\n", status, message);
        (void)close(fd);
    }
}

static void on_key_press(void *userdata, unsigned int keycode)
{
    Playback *playback = userdata;

    if (playback->audio != NULL) {
        audio_play_key(playback->audio, keycode);
    }
}

static int run_application(const char *initial_pack_dir, int test_audio, int startup_fd)
{
    SoundPack pack;
    Playback playback = {NULL};
    Input *input = NULL;
    char *active_pack_dir;
    char error[512];
    char audio_info[256];
    char startup_info[STARTUP_MESSAGE_SIZE];
    unsigned int current_volume;
    int lock_fd = -1;
    int result = -1;
    int startup_sent = 0;

    active_pack_dir = strdup(initial_pack_dir);
    if (active_pack_dir == NULL) {
        (void)snprintf(error, sizeof(error), "Out of memory while starting keysmash");
        goto cleanup;
    }
    install_signal_handlers();
    error[0] = '\0';
    if (!test_audio) {
        lock_fd = control_lock(error, sizeof(error));
        if (lock_fd < 0) {
            goto cleanup;
        }
    }
    if (pack_load(&pack, active_pack_dir, error, sizeof(error)) != 0) {
        goto cleanup;
    }
    current_volume = soundlib_volume_percent();
    if (audio_open(&playback.audio, &pack, active_pack_dir, current_volume, error,
                   sizeof(error)) != 0) {
        goto cleanup;
    }
    audio_describe(playback.audio, audio_info, sizeof(audio_info));

    if (test_audio) {
        struct timespec remaining = {0, 600000000L};

        audio_play_key(playback.audio, KEY_A);
        (void)printf("%s\nAudio test: %s\n", pack.name, audio_info);
        (void)fflush(stdout);
        while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR &&
               !stop_requested) {
        }
        result = 0;
        goto cleanup;
    }

    if (input_open(&input, on_key_press, &playback, error, sizeof(error)) != 0) {
        goto cleanup;
    }
    (void)snprintf(startup_info, sizeof(startup_info), "%s; %s input; %s",
                   pack.name, input_backend_name(input), audio_info);
    send_startup(startup_fd, "OK", startup_info);
    startup_fd = -1;
    startup_sent = 1;
    (void)printf("%s\nPress Ctrl+C to stop.\n", startup_info);
    (void)fflush(stdout);

    while (!stop_requested) {
        if (reload_requested) {
            int reload_result;

            reload_requested = 0;
            reload_result = reload_audio(&playback, &pack, &active_pack_dir,
                                         &current_volume, error, sizeof(error));
            if (reload_result < 0) {
                goto cleanup;
            }
            if (reload_result == 0) {
                (void)printf("Switched to %s\n", pack.name);
                (void)fflush(stdout);
            } else {
                (void)fprintf(stderr, "keysmash: could not switch sounds: %s\n", error);
            }
        }
        if (volume_reload_requested) {
            unsigned int volume_percent;

            volume_reload_requested = 0;
            volume_percent = soundlib_volume_percent();
            if (volume_percent != current_volume) {
                current_volume = volume_percent;
                audio_set_volume_percent(playback.audio, current_volume);
                (void)printf("Volume set to %u%%\n", current_volume);
                (void)fflush(stdout);
            }
        }
        if (input_poll(input, 100) != 0) {
            (void)snprintf(error, sizeof(error), "%s", input_error(input));
            goto cleanup;
        }
    }
    result = 0;

cleanup:
    if (result != 0 && !startup_sent) {
        send_startup(startup_fd, "ERR", error);
        startup_fd = -1;
        (void)fprintf(stderr, "keysmash: %s\n", error);
    } else if (result != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
    }
    if (startup_fd >= 0) {
        (void)close(startup_fd);
    }
    input_close(input);
    audio_close(playback.audio);
    free(active_pack_dir);
    if (lock_fd >= 0) {
        (void)close(lock_fd);
    }
    return result;
}

static int start_instance(const char *pack_dir)
{
    char error[512];
    pid_t existing = -1;
    ControlState state = control_status(&existing, error, sizeof(error));
    int descriptors[2];
    pid_t child;

    if (state == CONTROL_ERROR) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return -1;
    }
    if (state == CONTROL_RUNNING) {
        (void)printf("keysmash is already running (pid %ld)\n", (long)existing);
        return 0;
    }
    if (pipe2(descriptors, O_CLOEXEC) != 0) {
        (void)fprintf(stderr, "keysmash: cannot create startup pipe: %s\n",
                      strerror(errno));
        return -1;
    }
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
        if (setsid() < 0) {
            (void)dprintf(descriptors[1], "ERR Cannot detach: %s\n", strerror(errno));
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
        result = run_application(pack_dir, 0, descriptors[1]);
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

static int scan_library(SoundLibrary **out)
{
    SoundLibrary *library = malloc(sizeof(*library));
    char error[512];

    if (library == NULL) {
        (void)fprintf(stderr, "keysmash: out of memory while loading the sound library\n");
        return -1;
    }
    if (soundlib_scan(library, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        free(library);
        return -1;
    }
    *out = library;
    return 0;
}

static int command_list(void)
{
    SoundLibrary *library;
    char selected[SOUND_ID_CAPACITY];
    char error[512];
    size_t i;

    if (scan_library(&library) != 0) {
        return 1;
    }
    if (soundlib_selected_id(library, selected, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        free(library);
        return 1;
    }
    (void)printf("  %-20s %-32s %s\n", "ID", "NAME", "KIND");
    for (i = 0; i < library->count; ++i) {
        const SoundEntry *entry = &library->entries[i];

        (void)printf("%c %-20s %-32s %s\n",
                     strcmp(entry->id, selected) == 0 ? '*' : ' ', entry->id,
                     entry->name, entry->built_in ? "built-in" : "imported");
    }
    free(library);
    return 0;
}

static void notify_running_reload(int report)
{
    char error[512];
    int running = 0;

    if (control_request_reload(&running, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: sound saved, but %s\n", error);
        return;
    }
    if (running && report) {
        (void)printf("Running keysmash will switch to it.\n");
    }
}

static void notify_running_volume(int report)
{
    char error[512];
    int running = 0;

    if (control_request_volume(&running, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: volume saved, but %s\n", error);
        return;
    }
    if (running && report) {
        (void)printf("Running keysmash will use the new volume.\n");
    }
}

static int command_volume(const char *argument)
{
    char error[512];
    unsigned int percent;

    if (argument == NULL) {
        (void)printf("Volume: %u%%\n", soundlib_volume_percent());
        return 0;
    }
    if (soundlib_parse_volume(argument, &percent) != 0) {
        (void)fprintf(stderr,
                      "keysmash: invalid volume \"%s\"; use a whole number from 0 to %u\n",
                      argument, SOUND_MAX_VOLUME_PERCENT);
        return 2;
    }
    if (soundlib_save_volume_percent(percent, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    (void)printf("Volume set to %u%%.\n", percent);
    notify_running_volume(1);
    return 0;
}

static int command_select(const char *query)
{
    SoundLibrary *library;
    const SoundEntry *entry;
    char error[512];

    if (scan_library(&library) != 0) {
        return 1;
    }
    entry = soundlib_find(library, query);
    if (entry == NULL) {
        (void)fprintf(stderr, "keysmash: no sound matches \"%s\"; run 'keysmash list'\n",
                      query);
        free(library);
        return 1;
    }
    if (soundlib_save_selected(entry->id, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        free(library);
        return 1;
    }
    (void)printf("Selected %s (%s).\n", entry->name, entry->id);
    free(library);
    notify_running_reload(1);
    return 0;
}

static int command_import(const char *file, const char *name)
{
    SoundLibrary *library;
    SoundEntry imported;
    uint32_t duration_ms = 0;
    char error[512];

    if (scan_library(&library) != 0) {
        return 1;
    }
    if (soundlib_import(library, file, name, &imported, &duration_ms, error,
                        sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        free(library);
        return 1;
    }
    (void)printf("Imported \"%s\" (%s, %u ms).\n", imported.name, imported.id,
                 duration_ms);
    (void)printf("Run 'keysmash select %s' to use it.\n", imported.id);
    free(library);
    return 0;
}

static int command_remove(const char *query)
{
    SoundLibrary *library;
    const SoundEntry *entry;
    char removed_id[SOUND_ID_CAPACITY];
    char removed_name[PACK_NAME_CAPACITY];
    char error[512];
    int was_selected = 0;
    int result;

    if (scan_library(&library) != 0) {
        return 1;
    }
    entry = soundlib_find(library, query);
    if (entry == NULL) {
        (void)fprintf(stderr, "keysmash: no sound matches \"%s\"; run 'keysmash list'\n",
                      query);
        free(library);
        return 1;
    }
    (void)snprintf(removed_name, sizeof(removed_name), "%s", entry->name);
    result = soundlib_remove(library, query, removed_id, &was_selected, error,
                             sizeof(error));
    free(library);
    if (result < 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    (void)printf("Removed \"%s\" (%s).\n", removed_name, removed_id);
    if (was_selected) {
        (void)printf("Selected sound reset to %s.\n", SOUND_DEFAULT_NAME);
        notify_running_reload(1);
    }
    return 0;
}

/* Removes the installed program, never a build in the source tree: either the
 * running copy itself when it lives in ~/.local/bin, or the conventional
 * ~/.local/bin/keysmash when running from elsewhere. */
static void remove_program(void)
{
    const char *home = getenv("HOME");
    char executable[PATH_MAX];
    char install_dir[PATH_MAX];
    char install_path[PATH_MAX];
    size_t dir_length;
    ssize_t length;

    length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (length <= 0 || (size_t)length >= sizeof(executable) - 1) {
        (void)printf("No installed program to remove.\n");
        return;
    }
    executable[length] = '\0';
    if (home == NULL || *home == '\0' ||
        snprintf(install_dir, sizeof(install_dir), "%s/.local/bin", home) >=
            (int)sizeof(install_dir) ||
        snprintf(install_path, sizeof(install_path), "%s/keysmash", install_dir) >=
            (int)sizeof(install_path)) {
        (void)printf("No installed program to remove (running from %s)\n", executable);
        return;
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
    if (access(install_path, F_OK) == 0) {
        if (unlink(install_path) == 0) {
            (void)printf("Removed the program (%s)\n", install_path);
        } else {
            (void)fprintf(stderr, "keysmash: cannot remove %s: %s\n", install_path,
                          strerror(errno));
        }
        return;
    }
    (void)printf("No installed program to remove (running from %s)\n", executable);
}

static int command_uninstall(void)
{
    char error[512];
    char data_dir[4096];
    char config_dir[4096];
    int stopped;

    stopped = control_stop(error, sizeof(error));
    if (stopped < 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    (void)printf(stopped == 0 ? "keysmash stopped\n" : "keysmash was not running\n");
    if (control_autostart(0, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    (void)printf("Autostart disabled.\n");
    if (soundlib_data_dir(data_dir, sizeof(data_dir), error, sizeof(error)) != 0 ||
        soundlib_config_dir(config_dir, sizeof(config_dir), error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    if (access(data_dir, F_OK) == 0) {
        if (soundlib_remove_tree(data_dir, error, sizeof(error)) != 0) {
            (void)fprintf(stderr, "keysmash: %s\n", error);
            return 1;
        }
        (void)printf("Removed sounds (%s)\n", data_dir);
    } else {
        (void)printf("No sounds to remove.\n");
    }
    if (access(config_dir, F_OK) == 0) {
        if (soundlib_remove_tree(config_dir, error, sizeof(error)) != 0) {
            (void)fprintf(stderr, "keysmash: %s\n", error);
            return 1;
        }
        (void)printf("Removed settings (%s)\n", config_dir);
    } else {
        (void)printf("No settings to remove.\n");
    }
    remove_program();
    (void)printf("keysmash uninstalled.\n");
    return 0;
}

static void print_usage(FILE *stream)
{
    (void)fprintf(stream,
                  "Usage: keysmash COMMAND [OPTIONS]\n"
                  "\n"
                  "Commands:\n"
                  "  run              Run in the foreground (Ctrl+C stops)\n"
                  "  start            Start in the background\n"
                  "  stop             Stop the background process\n"
                  "  restart          Restart the background process\n"
                  "  status           Show whether keysmash is running\n"
                  "  test             Play the selected sound once\n"
                  "  list             List built-in and imported sounds\n"
                  "  select NAME      Select a sound and switch a running instance\n"
                  "  volume [PERCENT] Show or set overall volume (whole numbers)\n"
                  "  import FILE [--name NAME]  Import a WAV, OGG, MP3, or FLAC sound\n"
                  "  remove NAME      Remove an imported sound\n"
                  "  autostart on|off Enable or disable login autostart\n"
                  "  uninstall        Stop keysmash and remove its sounds,\n"
                  "                   settings, autostart, and program\n"
                  "  version          Print the version\n"
                  "\n"
                  "run, start, restart, and test also accept --pack DIR.\n"
                  "KEYSMASH_PACK may be used instead of --pack DIR.\n");
}

int main(int argc, char **argv)
{
    const char *command;
    const char *pack_argument = NULL;
    char error[512];
    char *pack_dir;
    int i;
    int result = 0;

    if (argc < 2) {
        print_usage(stderr);
        return 2;
    }
    command = argv[1];
    if (strcmp(command, "help") == 0 || strcmp(command, "--help") == 0 ||
        strcmp(command, "-h") == 0) {
        print_usage(stdout);
        return 0;
    }
    if (strcmp(command, "version") == 0 || strcmp(command, "--version") == 0) {
        (void)printf("keysmash %s\n", KEYSMASH_VERSION);
        return 0;
    }
    if (strcmp(command, "autostart") == 0) {
        int enable;

        if (argc != 3 || (strcmp(argv[2], "on") != 0 && strcmp(argv[2], "off") != 0)) {
            (void)fprintf(stderr, "Usage: keysmash autostart on|off\n");
            return 2;
        }
        enable = strcmp(argv[2], "on") == 0;
        if (control_autostart(enable, error, sizeof(error)) != 0) {
            (void)fprintf(stderr, "keysmash: %s\n", error);
            return 1;
        }
        (void)printf("Autostart %s.\n", enable ? "enabled" : "disabled");
        return 0;
    }
    if (strcmp(command, "uninstall") == 0) {
        if (argc != 2) {
            (void)fprintf(stderr, "Usage: keysmash uninstall\n");
            return 2;
        }
        return command_uninstall();
    }
    if (strcmp(command, "list") == 0) {
        if (argc != 2) {
            (void)fprintf(stderr, "Usage: keysmash list\n");
            return 2;
        }
        return command_list();
    }
    if (strcmp(command, "select") == 0) {
        if (argc != 3) {
            (void)fprintf(stderr, "Usage: keysmash select NAME\n");
            return 2;
        }
        return command_select(argv[2]);
    }
    if (strcmp(command, "volume") == 0) {
        if (argc > 3) {
            (void)fprintf(stderr, "Usage: keysmash volume [PERCENT]\n");
            return 2;
        }
        return command_volume(argc == 3 ? argv[2] : NULL);
    }
    if (strcmp(command, "remove") == 0) {
        if (argc != 3) {
            (void)fprintf(stderr, "Usage: keysmash remove NAME\n");
            return 2;
        }
        return command_remove(argv[2]);
    }
    if (strcmp(command, "import") == 0) {
        const char *file = NULL;
        const char *name = NULL;

        for (i = 2; i < argc; ++i) {
            if (strcmp(argv[i], "--name") == 0) {
                if (name != NULL || i + 1 >= argc) {
                    (void)fprintf(stderr, "Usage: keysmash import FILE [--name NAME]\n");
                    return 2;
                }
                name = argv[++i];
            } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
                (void)fprintf(stderr, "keysmash: unknown option for import: %s\n",
                              argv[i]);
                return 2;
            } else if (file == NULL) {
                file = argv[i];
            } else {
                (void)fprintf(stderr, "Usage: keysmash import FILE [--name NAME]\n");
                return 2;
            }
        }
        if (file == NULL) {
            (void)fprintf(stderr, "Usage: keysmash import FILE [--name NAME]\n");
            return 2;
        }
        return command_import(file, name);
    }

    for (i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--pack") == 0 && i + 1 < argc && pack_argument == NULL) {
            pack_argument = argv[++i];
        } else {
            (void)fprintf(stderr, "keysmash: unknown or incomplete option: %s\n", argv[i]);
            return 2;
        }
    }

    if (strcmp(command, "status") == 0) {
        pid_t pid = -1;
        ControlState state = control_status(&pid, error, sizeof(error));

        if (state == CONTROL_ERROR) {
            (void)fprintf(stderr, "keysmash: %s\n", error);
            return 1;
        }
        if (state == CONTROL_RUNNING) {
            (void)printf("keysmash is running (pid %ld)\n", (long)pid);
            return 0;
        }
        (void)printf("keysmash is stopped\n");
        return 3;
    }
    if (strcmp(command, "stop") == 0) {
        result = control_stop(error, sizeof(error));
        if (result < 0) {
            (void)fprintf(stderr, "keysmash: %s\n", error);
            return 1;
        }
        (void)printf(result == 0 ? "keysmash stopped\n" : "keysmash was not running\n");
        return 0;
    }
    if (strcmp(command, "run") != 0 && strcmp(command, "start") != 0 &&
        strcmp(command, "restart") != 0 && strcmp(command, "test") != 0) {
        (void)fprintf(stderr, "keysmash: unknown command: %s\n", command);
        print_usage(stderr);
        return 2;
    }

    pack_dir = resolve_pack(pack_argument, error, sizeof(error));
    if (pack_dir == NULL) {
        (void)fprintf(stderr, "keysmash: %s\n", error);
        return 1;
    }
    if (strcmp(command, "run") == 0) {
        result = run_application(pack_dir, 0, -1);
    } else if (strcmp(command, "test") == 0) {
        result = run_application(pack_dir, 1, -1);
    } else {
        if (strcmp(command, "restart") == 0) {
            int stopped = control_stop(error, sizeof(error));
            if (stopped < 0) {
                (void)fprintf(stderr, "keysmash: %s\n", error);
                free(pack_dir);
                return 1;
            }
        }
        result = start_instance(pack_dir);
    }
    free(pack_dir);
    return result == 0 ? 0 : 1;
}
