#include "input.h"

#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned int seen_key;

static int is_modifier(unsigned int keycode)
{
    return keycode == KEY_LEFTCTRL || keycode == KEY_RIGHTCTRL ||
           keycode == KEY_LEFTSHIFT || keycode == KEY_RIGHTSHIFT ||
           keycode == KEY_LEFTALT || keycode == KEY_RIGHTALT ||
           keycode == KEY_LEFTMETA || keycode == KEY_RIGHTMETA;
}

static void on_key(void *userdata, unsigned int keycode)
{
    (void)userdata;
    if (!is_modifier(keycode)) {
        seen_key = keycode;
    }
}

int main(void)
{
    Input *input;
    char error[512];
    int attempt;
    int command_result;

    if (input_open(&input, on_key, NULL, error, sizeof(error)) != 0) {
        (void)fprintf(stderr, "input_open: %s\n", error);
        return 1;
    }
    (void)printf("Input backend: %s\n", input_backend_name(input));
    (void)fflush(stdout);
    command_result = system("xdotool key --clearmodifiers F24 >/dev/null 2>&1");
    if (command_result != 0) {
        (void)fprintf(stderr, "xdotool could not generate F24\n");
        input_close(input);
        return 1;
    }
    for (attempt = 0; attempt < 200 && seen_key == 0; ++attempt) {
        if (input_poll(input, 10) != 0) {
            (void)fprintf(stderr, "input_poll: %s\n", input_error(input));
            input_close(input);
            return 1;
        }
    }
    input_close(input);
    if (seen_key == 0) {
        (void)fprintf(stderr, "Did not receive the generated F24 event\n");
        return 1;
    }
    /* xdotool may temporarily bind F24 to any unused X11 keycode. */
    (void)printf("Input event OK: generated F24 arrived as keycode %u\n", seen_key);
    return 0;
}
