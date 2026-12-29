/* Windows input backend: a WH_KEYBOARD_LL low-level hook.
 *
 * The hook must be installed by a thread with a message loop, so input_open
 * starts one dedicated thread; key events arrive there and are pushed to the
 * audio mixer directly (audio_play_key is lock-free). The main loop never
 * blocks here: control_poll_requests() does the waiting and input_poll()
 * merely checks that the hook thread is still alive.
 *
 * Virtual-key codes are translated into the shared evdev key space from
 * common/keycodes.h, so every sound pack behaves exactly as on Linux and
 * macOS. Auto-repeat is filtered by tracking which keys are currently held:
 * a keydown for a key that is already down is a repeat. */

#include "input.h"

#include "keycodes.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char vk;
    short keycode;
    short extended_keycode; /* used when the LLKHF_EXTENDED flag is set */
} VkMapping;

/* Virtual key to evdev keycode. Zero means unmapped. */
static const VkMapping VK_MAPPINGS[] = {
    {0x08, KEY_BACKSPACE, 0},                /* VK_BACK */
    {0x09, KEY_TAB, 0},                      /* VK_TAB */
    {0x0D, KEY_ENTER, KEY_KPENTER},          /* VK_RETURN (+ extended = numpad) */
    {0x10, KEY_LEFTSHIFT, 0},                /* VK_SHIFT */
    {0x11, KEY_LEFTCTRL, 0},                 /* VK_CONTROL */
    {0x12, KEY_LEFTALT, 0},                  /* VK_MENU (alt) */
    {0x13, KEY_PAUSE, 0},                    /* VK_PAUSE */
    {0x14, KEY_CAPSLOCK, 0},                 /* VK_CAPITAL */
    {0x1B, KEY_ESC, 0},                      /* VK_ESCAPE */
    {0x20, KEY_SPACE, 0},                    /* VK_SPACE */
    {0x21, KEY_PAGEUP, 0},                   /* VK_PRIOR */
    {0x22, KEY_PAGEDOWN, 0},                 /* VK_NEXT */
    {0x23, KEY_END, 0},                      /* VK_END */
    {0x24, KEY_HOME, 0},                     /* VK_HOME */
    {0x25, KEY_LEFT, 0},                     /* VK_LEFT */
    {0x26, KEY_UP, 0},                       /* VK_UP */
    {0x27, KEY_RIGHT, 0},                    /* VK_RIGHT */
    {0x28, KEY_DOWN, 0},                     /* VK_DOWN */
    {0x2D, KEY_INSERT, 0},                   /* VK_INSERT */
    {0x2E, KEY_DELETE, 0},                   /* VK_DELETE */
    {0x2A, KEY_SYSRQ, 0},                    /* VK_PRINT (print screen) */
    {0x30, KEY_0, 0}, {0x31, KEY_1, 0}, {0x32, KEY_2, 0}, {0x33, KEY_3, 0},
    {0x34, KEY_4, 0}, {0x35, KEY_5, 0}, {0x36, KEY_6, 0}, {0x37, KEY_7, 0},
    {0x38, KEY_8, 0}, {0x39, KEY_9, 0},
    {0x41, KEY_A, 0}, {0x42, KEY_B, 0}, {0x43, KEY_C, 0}, {0x44, KEY_D, 0},
    {0x45, KEY_E, 0}, {0x46, KEY_F, 0}, {0x47, KEY_G, 0}, {0x48, KEY_H, 0},
    {0x49, KEY_I, 0}, {0x4A, KEY_J, 0}, {0x4B, KEY_K, 0}, {0x4C, KEY_L, 0},
    {0x4D, KEY_M, 0}, {0x4E, KEY_N, 0}, {0x4F, KEY_O, 0}, {0x50, KEY_P, 0},
    {0x51, KEY_Q, 0}, {0x52, KEY_R, 0}, {0x53, KEY_S, 0}, {0x54, KEY_T, 0},
    {0x55, KEY_U, 0}, {0x56, KEY_V, 0}, {0x57, KEY_W, 0}, {0x58, KEY_X, 0},
    {0x59, KEY_Y, 0}, {0x5A, KEY_Z, 0},
    {0x5B, KEY_LEFTMETA, 0},                 /* VK_LWIN */
    {0x5C, KEY_RIGHTMETA, 0},                /* VK_RWIN */
    {0x5D, KEY_MENU, 0},                     /* VK_APPS (context menu) */
    {0x60, KEY_KP0, 0}, {0x61, KEY_KP1, 0}, {0x62, KEY_KP2, 0},
    {0x63, KEY_KP3, 0}, {0x64, KEY_KP4, 0}, {0x65, KEY_KP5, 0},
    {0x66, KEY_KP6, 0}, {0x67, KEY_KP7, 0}, {0x68, KEY_KP8, 0},
    {0x69, KEY_KP9, 0},
    {0x6A, KEY_KPASTERISK, 0},               /* VK_MULTIPLY */
    {0x6B, KEY_KPPLUS, 0},                   /* VK_ADD */
    {0x6D, KEY_KPMINUS, 0},                  /* VK_SUBTRACT */
    {0x6E, KEY_KPDOT, 0},                    /* VK_DECIMAL */
    {0x6F, KEY_KPSLASH, 0},                  /* VK_DIVIDE */
    {0x70, KEY_F1, 0}, {0x71, KEY_F2, 0}, {0x72, KEY_F3, 0}, {0x73, KEY_F4, 0},
    {0x74, KEY_F5, 0}, {0x75, KEY_F6, 0}, {0x76, KEY_F7, 0}, {0x77, KEY_F8, 0},
    {0x78, KEY_F9, 0}, {0x79, KEY_F10, 0}, {0x7A, KEY_F11, 0}, {0x7B, KEY_F12, 0},
    {0x90, KEY_NUMLOCK, 0},                  /* VK_NUMLOCK */
    {0x91, KEY_SCROLLLOCK, 0},               /* VK_SCROLL */
    {0xA0, KEY_LEFTSHIFT, 0},                /* VK_LSHIFT */
    {0xA1, KEY_RIGHTSHIFT, 0},               /* VK_RSHIFT */
    {0xA2, KEY_LEFTCTRL, 0},                 /* VK_LCONTROL */
    {0xA3, KEY_RIGHTCTRL, 0},                /* VK_RCONTROL */
    {0xA4, KEY_LEFTALT, 0},                  /* VK_LMENU */
    {0xA5, KEY_RIGHTALT, 0},                 /* VK_RMENU */
    {0xBA, KEY_SEMICOLON, 0},                /* VK_OEM_1 (;:) */
    {0xBB, KEY_EQUAL, 0},                    /* VK_OEM_PLUS (=+) */
    {0xBC, KEY_COMMA, 0},                    /* VK_OEM_COMMA */
    {0xBD, KEY_MINUS, 0},                    /* VK_OEM_MINUS (-_) */
    {0xBE, KEY_DOT, 0},                      /* VK_OEM_PERIOD */
    {0xBF, KEY_SLASH, 0},                    /* VK_OEM_2 (/?) */
    {0xC0, KEY_GRAVE, 0},                    /* VK_OEM_3 (`~) */
    {0xDB, KEY_LEFTBRACE, 0},                /* VK_OEM_4 ([{) */
    {0xDC, KEY_BACKSLASH, 0},                /* VK_OEM_5 (\|) */
    {0xDD, KEY_RIGHTBRACE, 0},               /* VK_OEM_6 (]}) */
    {0xDE, KEY_APOSTROPHE, 0},               /* VK_OEM_7 ('") */
    {0xE2, KEY_102ND, 0},                    /* VK_OEM_102 (<>|) */
};

struct Input {
    KeyPressCallback callback;
    void *userdata;
    HANDLE thread;
    volatile DWORD thread_id;
    HHOOK hook;
    HANDLE done_event;
    volatile LONG ready;
    volatile LONG failed;
    unsigned char down[256];
    char error[256];
};

/* WH_KEYBOARD_LL callbacks carry no user pointer; keysmash is single
 * instance, so the hook thread publishes itself here. */
static struct Input *hook_input;

static void set_error(Input *input, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    (void)vsnprintf(input->error, sizeof(input->error), format, args);
    va_end(args);
}

static int vk_to_keycode(unsigned char vk, unsigned int extended)
{
    size_t i;

    for (i = 0; i < sizeof(VK_MAPPINGS) / sizeof(VK_MAPPINGS[0]); ++i) {
        if (VK_MAPPINGS[i].vk == vk) {
            if (extended && VK_MAPPINGS[i].extended_keycode != 0) {
                return VK_MAPPINGS[i].extended_keycode;
            }
            return VK_MAPPINGS[i].keycode;
        }
    }
    return 0;
}

static LRESULT CALLBACK keyboard_hook(int code, WPARAM wparam, LPARAM lparam)
{
    Input *input = hook_input;

    if (input != NULL && code == HC_ACTION) {
        const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lparam;
        unsigned char vk = (unsigned char)(kb->vkCode & 0xffU);

        if (kb->vkCode < 256) {
            if ((kb->flags & LLKHF_UP) != 0) {
                input->down[vk] = 0;
            } else if (input->down[vk] == 0) {
                /* Ignore auto-repeat: a keydown for a key that is held. */
                input->down[vk] = 1;
                if (wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN) {
                    int keycode = vk_to_keycode(vk, (kb->flags & LLKHF_EXTENDED) != 0);

                    if (keycode > 0 && keycode < KEY_CNT) {
                        input->callback(input->userdata, (unsigned int)keycode);
                    }
                }
            }
        }
    }
    return CallNextHookEx(NULL, code, wparam, lparam);
}

static DWORD WINAPI hook_thread(void *argument)
{
    Input *input = argument;
    MSG message;

    input->thread_id = GetCurrentThreadId();
    input->hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard_hook,
                                    GetModuleHandleW(NULL), 0);
    if (input->hook == NULL) {
        set_error(input, "Cannot install the keyboard hook: error %lu", GetLastError());
        InterlockedExchange(&input->failed, 1);
        SetEvent(input->done_event);
        return 1;
    }
    InterlockedExchange(&input->ready, 1);
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        /* The low-level hook delivers through the message queue; pump it. */
    }
    (void)UnhookWindowsHookEx(input->hook);
    input->hook = NULL;
    SetEvent(input->done_event);
    return 0;
}

static int input_wait_ready(Input *input, char *error, size_t error_size)
{
    int attempt;

    for (attempt = 0; attempt < 100; ++attempt) {
        if (input->failed) {
            if (error != NULL && error_size > 0) {
                (void)snprintf(error, error_size, "%s", input->error);
            }
            return -1;
        }
        if (input->ready) {
            return 0;
        }
        if (WaitForSingleObject(input->done_event, 50) == WAIT_OBJECT_0) {
            /* The thread exited before becoming ready. */
            if (error != NULL && error_size > 0) {
                (void)snprintf(error, error_size, "%s",
                               input->error[0] != '\0' ? input->error
                                                        : "The keyboard hook thread stopped");
            }
            return -1;
        }
    }
    if (error != NULL && error_size > 0) {
        (void)snprintf(error, error_size, "The keyboard hook did not start in time");
    }
    return -1;
}

int input_open(Input **out, KeyPressCallback callback, void *userdata,
               char *error, size_t error_size)
{
    Input *input;

    *out = NULL;
    input = calloc(1, sizeof(*input));
    if (input == NULL) {
        if (error != NULL && error_size > 0) {
            (void)snprintf(error, error_size, "Out of memory while opening keyboard input");
        }
        return -1;
    }
    input->callback = callback;
    input->userdata = userdata;
    input->done_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (input->done_event == NULL) {
        free(input);
        if (error != NULL && error_size > 0) {
            (void)snprintf(error, error_size, "Cannot create the input thread event");
        }
        return -1;
    }
    hook_input = input;
    input->thread = CreateThread(NULL, 0, hook_thread, input, 0, NULL);
    if (input->thread == NULL ||
        input_wait_ready(input, error, error_size) != 0) {
        if (input->thread != NULL) {
            (void)WaitForSingleObject(input->thread, 2000);
            (void)CloseHandle(input->thread);
        }
        (void)CloseHandle(input->done_event);
        hook_input = NULL;
        free(input);
        return -1;
    }
    *out = input;
    return 0;
}

int input_poll(Input *input, int timeout_ms)
{
    (void)timeout_ms; /* key events arrive on the hook thread; never wait */
    if (input->failed || input->ready == 0) {
        return -1;
    }
    if (WaitForSingleObject(input->done_event, 0) == WAIT_OBJECT_0) {
        /* The message loop ended: the hook is gone. */
        return -1;
    }
    return 0;
}

void input_close(Input *input)
{
    if (input == NULL) {
        return;
    }
    if (input->thread_id != 0) {
        (void)PostThreadMessageW(input->thread_id, WM_QUIT, 0, 0);
    }
    if (input->thread != NULL) {
        (void)WaitForSingleObject(input->thread, 2000);
        (void)CloseHandle(input->thread);
    }
    if (input->done_event != NULL) {
        (void)CloseHandle(input->done_event);
    }
    hook_input = NULL;
    free(input);
}

const char *input_backend_name(const Input *input)
{
    (void)input;
    return "Windows keyboard hook";
}

const char *input_error(const Input *input)
{
    return input->error[0] != '\0' ? input->error : "The keyboard hook stopped";
}
