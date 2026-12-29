#ifndef KEYSMASH_CONTROL_H
#define KEYSMASH_CONTROL_H

#include <stddef.h>

typedef enum {
    CONTROL_ERROR = -1,
    CONTROL_STOPPED = 0,
    CONTROL_RUNNING = 1
} ControlState;

typedef enum {
    CONTROL_REQUEST_NONE = 0,
    CONTROL_REQUEST_RELOAD,
    CONTROL_REQUEST_VOLUME,
    CONTROL_REQUEST_QUIT
} ControlRequest;

/* The foreground entry point used by control_spawn_background; it mirrors
 * run_application() in main.c. startup_fd follows send_startup() in
 * main.c: a writable descriptor, or -1 for none. */
typedef int (*ControlForeground)(const char *pack_dir, int test_audio, int startup_fd,
                                 void *userdata);

/* Acquire the single-instance lock. Returns an opaque handle to pass to
 * control_release, or NULL on failure (already running counts as failure). */
void *control_lock(char *error, size_t error_size);
void control_release(void *lock);

ControlState control_status(unsigned long *pid, char *error, size_t error_size);
/* Returns 1 when already stopped, 0 after stopping, and -1 on error. */
int control_stop(char *error, size_t error_size);
/* Asks a running instance to reload the selected library sound. */
int control_request_reload(int *was_running, char *error, size_t error_size);
/* Asks a running instance to apply the saved volume. */
int control_request_volume(int *was_running, char *error, size_t error_size);
int control_autostart(int enable, char *error, size_t error_size);

/* Removes the installed program (never a build in the source tree) and
 * prints what it did. Used by "keysmash uninstall". */
void control_remove_program(void);

/* Install the terminal/process handlers (Ctrl+C and friends) that turn
 * external events into control_poll_requests() results. Called once before
 * the run loop; also creates the request channels other keysmash processes
 * signal through. */
int control_install_handlers(char *error, size_t error_size);

/* Writable descriptor carrying the "OK ..." startup line of a detached
 * background instance to the parent, or -1 when this process owns its
 * terminal and should print normally. Only the Windows backend detaches by
 * re-executing itself, so only it returns anything but -1. */
int control_startup_fd(void);

/* Wait up to timeout_ms for a request from another keysmash process or the
 * terminal and report it. Backends whose keyboard input runs on its own
 * thread return immediately; the main loop's input_poll() then does the
 * sleeping. Returns 0 on success (request may be CONTROL_REQUEST_NONE). */
int control_poll_requests(int timeout_ms, ControlRequest *request, char *error,
                          size_t error_size);

/* Run the foreground entry function as a detached background instance.
 * Prints the same "keysmash started (pid N)" / error lines as the POSIX
 * implementation and returns 0 on success. */
int control_spawn_background(const char *pack_dir, ControlForeground run, void *userdata,
                             char *error, size_t error_size);

#endif
