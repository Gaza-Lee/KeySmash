#ifndef KEYSMASH_INPUT_H
#define KEYSMASH_INPUT_H

#include <stddef.h>

typedef struct Input Input;
typedef void (*KeyPressCallback)(void *userdata, unsigned int keycode);

int input_open(Input **out, KeyPressCallback callback, void *userdata,
               char *error, size_t error_size);
int input_poll(Input *input, int timeout_ms);
void input_close(Input *input);
const char *input_backend_name(const Input *input);
const char *input_error(const Input *input);

#endif
