/* macOS input backend: a CGEventTap for key-down/key-up events.
 *
 * The tap runs on its own thread with its own CoreFoundation run loop; key
 * events arrive there and go straight to the lock-free audio mixer. The
 * main loop's input_poll() sleeps (interruptibly by signals) and only
 * checks that the tap thread is still alive.
 *
 * Monitoring the keyboard requires the user to trust keysmash: on first run
 * macOS shows "keysmash would like to monitor keyboard input" and the tap
 * only starts after the user approves it in System Settings under Privacy &
 * Security -> Input Monitoring (older systems: Accessibility).
 *
 * Mac virtual keys (the kVK_* constants, i.e. HID-derived values from
 * HIToolbox) are translated into the shared evdev key space from
 * common/keycodes.h so every sound pack behaves exactly as on Linux and
 * Windows. Auto-repeat is filtered by tracking held keys, just like the
 * Windows backend. */

#include "input.h"

#include "keycodes.h"

#include <Carbon/HIToolbox/Events.h>
#include <CoreFoundation/CFRunLoop.h>
#include <CoreGraphics/CGEvent.h>

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    unsigned char mac_vk;
    short keycode;
} MacVkMapping;

/* Mac virtual key (HIToolbox kVK_* value) to evdev keycode; 0 = unmapped. */
static const MacVkMapping MAC_VK_MAPPINGS[] = {
    {0x00, KEY_A},                    /* kVK_ANSI_A */
    {0x01, KEY_S},                    /* kVK_ANSI_S */
    {0x02, KEY_D},                    /* kVK_ANSI_D */
    {0x03, KEY_F},                    /* kVK_ANSI_F */
    {0x04, KEY_H},                    /* kVK_ANSI_H */
    {0x05, KEY_G},                    /* kVK_ANSI_G */
    {0x06, KEY_Z},                    /* kVK_ANSI_Z */
    {0x07, KEY_X},                    /* kVK_ANSI_X */
    {0x08, KEY_C},                    /* kVK_ANSI_C */
    {0x09, KEY_V},                    /* kVK_ANSI_V */
    {0x0B, KEY_B},                    /* kVK_ANSI_B */
    {0x0C, KEY_Q},                    /* kVK_ANSI_Q */
    {0x0D, KEY_W},                    /* kVK_ANSI_W */
    {0x0E, KEY_E},                    /* kVK_ANSI_E */
    {0x0F, KEY_R},                    /* kVK_ANSI_R */
    {0x10, KEY_Y},                    /* kVK_ANSI_Y */
    {0x11, KEY_T},                    /* kVK_ANSI_T */
    {0x12, KEY_1},                    /* kVK_ANSI_1 */
    {0x13, KEY_2},                    /* kVK_ANSI_2 */
    {0x14, KEY_3},                    /* kVK_ANSI_3 */
    {0x15, KEY_4},                    /* kVK_ANSI_4 */
    {0x16, KEY_6},                    /* kVK_ANSI_6 */
    {0x17, KEY_5},                    /* kVK_ANSI_5 */
    {0x18, KEY_EQUAL},                /* kVK_ANSI_Equal */
    {0x19, KEY_9},                    /* kVK_ANSI_9 */
    {0x1A, KEY_7},                    /* kVK_ANSI_7 */
    {0x1B, KEY_MINUS},                /* kVK_ANSI_Minus */
    {0x1C, KEY_8},                    /* kVK_ANSI_8 */
    {0x1D, KEY_0},                    /* kVK_ANSI_0 */
    {0x1E, KEY_RIGHTBRACE},           /* kVK_ANSI_RightBracket */
    {0x1F, KEY_O},                    /* kVK_ANSI_O */
    {0x20, KEY_U},                    /* kVK_ANSI_U */
    {0x21, KEY_LEFTBRACE},            /* kVK_ANSI_LeftBracket */
    {0x22, KEY_I},                    /* kVK_ANSI_I */
    {0x23, KEY_P},                    /* kVK_ANSI_P */
    {0x24, KEY_ENTER},                /* kVK_ANSI_Return */
    {0x25, KEY_L},                    /* kVK_ANSI_L */
    {0x26, KEY_J},                    /* kVK_ANSI_J */
    {0x27, KEY_APOSTROPHE},           /* kVK_ANSI_Quote */
    {0x28, KEY_K},                    /* kVK_ANSI_K */
    {0x29, KEY_SEMICOLON},            /* kVK_ANSI_Semicolon */
    {0x2A, KEY_BACKSLASH},            /* kVK_ANSI_Backslash */
    {0x2B, KEY_COMMA},                /* kVK_ANSI_Comma */
    {0x2C, KEY_SLASH},                /* kVK_ANSI_Slash */
    {0x2D, KEY_N},                    /* kVK_ANSI_N */
    {0x2E, KEY_M},                    /* kVK_ANSI_M */
    {0x2F, KEY_DOT},                  /* kVK_ANSI_Period */
    {0x30, KEY_TAB},                  /* kVK_ANSI_Tab */
    {0x31, KEY_SPACE},                /* kVK_ANSI_Space */
    {0x32, KEY_GRAVE},                /* kVK_ANSI_Grave */
    {0x33, KEY_BACKSPACE},            /* kVK_ANSI_Backspace */
    {0x35, KEY_ESC},                  /* kVK_Escape */
    {0x36, KEY_RIGHTMETA},            /* kVK_RightCommand */
    {0x37, KEY_LEFTMETA},             /* kVK_Command */
    {0x38, KEY_LEFTSHIFT},            /* kVK_Shift */
    {0x39, KEY_CAPSLOCK},             /* kVK_CapsLock */
    {0x3A, KEY_LEFTALT},              /* kVK_Option */
    {0x3B, KEY_LEFTCTRL},             /* kVK_Control */
    {0x3D, KEY_RIGHTALT},             /* kVK_RightOption */
    {0x3E, KEY_RIGHTCTRL},            /* kVK_RightControl */
    {0x41, KEY_KPDOT},                /* kVK_ANSI_KeypadDecimal */
    {0x43, KEY_KPASTERISK},           /* kVK_ANSI_KeypadMultiply */
    {0x45, KEY_KPPLUS},               /* kVK_ANSI_KeypadPlus */
    {0x47, KEY_NUMLOCK},              /* kVK_ANSI_KeypadClear */
    {0x4B, KEY_KPSLASH},              /* kVK_ANSI_KeypadDivide */
    {0x4C, KEY_KPENTER},              /* kVK_ANSI_KeypadEnter */
    {0x4E, KEY_KPMINUS},              /* kVK_ANSI_KeypadMinus */
    {0x52, KEY_KP0},                  /* kVK_ANSI_Keypad0 */
    {0x53, KEY_KP1},                  /* kVK_ANSI_Keypad1 */
    {0x54, KEY_KP2},                  /* kVK_ANSI_Keypad2 */
    {0x55, KEY_KP3},                  /* kVK_ANSI_Keypad3 */
    {0x56, KEY_KP4},                  /* kVK_ANSI_Keypad4 */
    {0x57, KEY_KP5},                  /* kVK_ANSI_Keypad5 */
    {0x58, KEY_KP6},                  /* kVK_ANSI_Keypad6 */
    {0x59, KEY_KP7},                  /* kVK_ANSI_Keypad7 */
    {0x5B, KEY_KP8},                  /* kVK_ANSI_Keypad8 */
    {0x5C, KEY_KP9},                  /* kVK_ANSI_Keypad9 */
    {0x5D, KEY_102ND},                /* kVK_JIS_Yen (extra key slot) */
    {0x5E, KEY_RO},                   /* kVK_JIS_Underscore (ro key) */
    {0x5F, KEY_KPMINUS},              /* kVK_JIS_KeypadComma */
    {0x60, KEY_F5},                   /* kVK_F5 */
    {0x61, KEY_F6},                   /* kVK_F6 */
    {0x62, KEY_F7},                   /* kVK_F7 */
    {0x63, KEY_F3},                   /* kVK_F3 */
    {0x64, KEY_F8},                   /* kVK_F8 */
    {0x65, KEY_F9},                   /* kVK_F9 */
    {0x67, KEY_F11},                  /* kVK_F11 */
    {0x68, KEY_RO},                   /* kVK_JIS_Kana */
    {0x6D, KEY_F10},                  /* kVK_F10 */
    {0x6F, KEY_F12},                  /* kVK_F12 */
    {0x72, KEY_INSERT},               /* kVK_Help (insert position) */
    {0x73, KEY_HOME},                 /* kVK_Home */
    {0x74, KEY_PAGEUP},               /* kVK_PageUp */
    {0x75, KEY_DELETE},               /* kVK_Delete (forward delete) */
    {0x76, KEY_F4},                   /* kVK_F4 */
    {0x77, KEY_END},                  /* kVK_End */
    {0x78, KEY_F2},                   /* kVK_F2 */
    {0x79, KEY_PAGEDOWN},             /* kVK_PageDown */
    {0x7A, KEY_F1},                   /* kVK_F1 */
    {0x7B, KEY_LEFT},                 /* kVK_LeftArrow */
    {0x7C, KEY_RIGHT},                /* kVK_RightArrow */
    {0x7D, KEY_DOWN},                 /* kVK_DownArrow */
    {0x7E, KEY_UP},                   /* kVK_UpArrow */
    {0x7F, KEY_SYSRQ},                /* power key slot (unused on desktops) */
};

struct Input {
    KeyPressCallback callback;
    void *userdata;
    pthread_t thread;
    CFMachPortRef tap;
    CFRunLoopRef run_loop;
    CFRunLoopSourceRef source;
    volatile int started;
    volatile int failed;
    volatile int stopping;
    unsigned char down[128];
    char error[256];
};

static void set_error(Input *input, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    (void)vsnprintf(input->error, sizeof(input->error), format, args);
    va_end(args);
}

static int mac_vk_to_keycode(unsigned char mac_vk)
{
    size_t i;

    for (i = 0; i < sizeof(MAC_VK_MAPPINGS) / sizeof(MAC_VK_MAPPINGS[0]); ++i) {
        if (MAC_VK_MAPPINGS[i].mac_vk == mac_vk) {
            return MAC_VK_MAPPINGS[i].keycode;
        }
    }
    return 0;
}

static CGEventRef tap_callback(CGEventTapProxy proxy, CGEventType type,
                               CGEventRef event, void *userinfo)
{
    Input *input = userinfo;

    (void)proxy;
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        /* The system disabled the tap (slow callback or user action); turn
         * it back on. */
        if (input->tap != NULL) {
            CGEventTapEnable(input->tap, true);
        }
        return event;
    }
    if (type == kCGEventKeyDown || type == kCGEventKeyUp) {
        CGKeyCode mac_vk = (CGKeyCode)CGEventGetIntegerValueField(
            event, kCGKeyboardEventKeycode);
        int keycode = 0;

        if (mac_vk < (CGKeyCode)sizeof(input->down)) {
            if (type == kCGEventKeyUp) {
                input->down[mac_vk] = 0;
            } else if (input->down[mac_vk] == 0) {
                /* Ignore auto-repeat: a keydown for a key that is held. */
                input->down[mac_vk] = 1;
                keycode = mac_vk_to_keycode((unsigned char)mac_vk);
                if (keycode > 0 && keycode < KEY_CNT) {
                    input->callback(input->userdata, (unsigned int)keycode);
                }
            }
        }
    }
    return event; /* pass every event through unchanged */
}

static void *tap_thread(void *argument)
{
    Input *input = argument;
    CFRunLoopRef loop = CFRunLoopGetCurrent();

    /* Listen-only needs Input Monitoring (not Accessibility) and can never
     * swallow or alter a keystroke. */
    input->tap = CGEventTapCreate(
        kCGSessionEventTap, kCGHeadAppendEventTap, kCGEventTapOptionListenOnly,
        CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp), tap_callback,
        input);
    if (input->tap == NULL) {
        set_error(input,
                  "macOS has not trusted keysmash with keyboard input yet. Open "
                  "System Settings, then Privacy & Security -> Input Monitoring "
                  "(or Accessibility), allow keysmash, and run keysmash again");
        input->failed = 1;
        input->started = 1;
        return NULL;
    }
    input->source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, input->tap, 0);
    if (input->source == NULL) {
        (void)CFMachPortInvalidate(input->tap);
        (void)CFRelease(input->tap);
        input->tap = NULL;
        set_error(input, "Cannot create the keyboard event source");
        input->failed = 1;
        input->started = 1;
        return NULL;
    }
    CFRunLoopAddSource(loop, input->source, kCFRunLoopCommonModes);
    CGEventTapEnable(input->tap, true);
    input->run_loop = loop;
    input->started = 1;
    CFRunLoopRun();
    /* Stopped from input_close(); release the tap here, on the thread that
     * owns the run loop, while it is still alive. */
    CFRunLoopRemoveSource(loop, input->source, kCFRunLoopCommonModes);
    (void)CFRelease(input->source);
    input->source = NULL;
    (void)CFMachPortInvalidate(input->tap);
    (void)CFRelease(input->tap);
    input->tap = NULL;
    return NULL;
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
    if (pthread_create(&input->thread, NULL, tap_thread, input) != 0) {
        free(input);
        if (error != NULL && error_size > 0) {
            (void)snprintf(error, error_size, "Cannot start the keyboard event thread");
        }
        return -1;
    }
    while (!input->started) {
        struct timespec delay = {0, 10000000L}; /* 10 ms */

        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {
        }
    }
    if (input->failed) {
        (void)pthread_join(input->thread, NULL);
        if (error != NULL && error_size > 0) {
            (void)snprintf(error, error_size, "%s", input->error);
        }
        free(input);
        return -1;
    }
    *out = input;
    return 0;
}

int input_poll(Input *input, int timeout_ms)
{
    struct timespec delay = {0, (long)(timeout_ms > 0 ? timeout_ms : 0) * 1000000L};

    /* Sleep interruptibly: control signals (Ctrl+C, reload, volume) break
     * the sleep, and the event tap delivers key events on its own thread. */
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR && !input->stopping) {
    }
    if (input->failed) {
        return -1;
    }
    return 0;
}

void input_close(Input *input)
{
    if (input == NULL) {
        return;
    }
    input->stopping = 1;
    if (input->run_loop != NULL) {
        CFRunLoopStop(input->run_loop);
    }
    (void)pthread_join(input->thread, NULL);
    free(input);
}

const char *input_backend_name(const Input *input)
{
    (void)input;
    return "macOS event tap";
}

const char *input_error(const Input *input)
{
    return input->error[0] != '\0' ? input->error : "The keyboard event tap stopped";
}
