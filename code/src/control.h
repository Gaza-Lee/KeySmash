#ifndef KEYSMASH_CONTROL_H
#define KEYSMASH_CONTROL_H

#include <stddef.h>
#include <sys/types.h>

typedef enum {
    CONTROL_ERROR = -1,
    CONTROL_STOPPED = 0,
    CONTROL_RUNNING = 1
} ControlState;

int control_lock(char *error, size_t error_size);
ControlState control_status(pid_t *pid, char *error, size_t error_size);
/* Returns 1 when already stopped, 0 after stopping, and -1 on error. */
int control_stop(char *error, size_t error_size);
/* Asks a running instance to reload the selected library sound. */
int control_request_reload(int *was_running, char *error, size_t error_size);
/* Asks a running instance to apply the saved volume. */
int control_request_volume(int *was_running, char *error, size_t error_size);
int control_autostart(int enable, char *error, size_t error_size);

#endif
