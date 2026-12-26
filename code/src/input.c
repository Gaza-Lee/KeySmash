#include "input.h"

#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/extensions/record.h>
#include <linux/input.h>

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MAX_INPUT_DEVICES 16
#define BITS_PER_LONG (sizeof(unsigned long) * 8U)
#define BIT_WORDS(maximum) (((maximum) + BITS_PER_LONG) / BITS_PER_LONG)
#define BIT_SET(value, array) ((array)[(value) / BITS_PER_LONG] & \
                               (1UL << ((value) % BITS_PER_LONG)))

typedef enum {
    BACKEND_NONE,
    BACKEND_EVDEV,
    BACKEND_X11
} InputBackend;

typedef struct {
    Display *(*open_display)(const char *);
    int (*close_display)(Display *);
    Status (*sync)(Display *, Bool);
    int (*free_memory)(void *);
} X11Api;

typedef struct {
    XRecordRange *(*alloc_range)(void);
    XRecordContext (*create_context)(Display *, int, XRecordClientSpec *, int,
                                     XRecordRange **, int);
    Status (*enable_async)(Display *, XRecordContext, XRecordInterceptProc, XPointer);
    void (*process_replies)(Display *);
    Status (*disable_context)(Display *, XRecordContext);
    Status (*free_context)(Display *, XRecordContext);
    void (*free_data)(XRecordInterceptData *);
} RecordApi;

struct Input {
    InputBackend backend;
    KeyPressCallback callback;
    void *userdata;
    int devices[MAX_INPUT_DEVICES];
    size_t device_count;
    Display *control_display;
    Display *data_display;
    void *x11_library;
    X11Api x11;
    void *record_library;
    RecordApi record;
    XRecordContext record_context;
    unsigned char last_release_code;
    uint32_t last_release_time;
    int release_pending;
    char error[256];
};

static void set_error(Input *input, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    (void)vsnprintf(input->error, sizeof(input->error), format, args);
    va_end(args);
}

static int has_event_prefix(const char *name)
{
    const char *digits;

    if (strncmp(name, "event", 5) != 0 || name[5] == '\0') {
        return 0;
    }
    for (digits = name + 5; *digits != '\0'; ++digits) {
        if (*digits < '0' || *digits > '9') {
            return 0;
        }
    }
    return 1;
}

static int is_keyboard(int fd)
{
    unsigned long event_bits[BIT_WORDS(EV_MAX + 1)] = {0};
    unsigned long key_bits[BIT_WORDS(KEY_MAX + 1)] = {0};

    if (ioctl(fd, EVIOCGBIT(0, sizeof(event_bits)), event_bits) < 0 ||
        !BIT_SET(EV_KEY, event_bits)) {
        return 0;
    }
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0) {
        return 0;
    }
    return BIT_SET(KEY_A, key_bits) && BIT_SET(KEY_Z, key_bits) &&
           BIT_SET(KEY_ENTER, key_bits);
}

static size_t open_evdev_keyboards(Input *input, int *permission_denied)
{
    DIR *directory;
    struct dirent *entry;

    input->device_count = 0;
    directory = opendir("/dev/input");
    if (directory == NULL) {
        return 0;
    }
    while ((entry = readdir(directory)) != NULL &&
           input->device_count < MAX_INPUT_DEVICES) {
        char path[512];
        int fd;

        if (!has_event_prefix(entry->d_name)) {
            continue;
        }
        if (snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name) >=
            (int)sizeof(path)) {
            continue;
        }
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            if (errno == EACCES || errno == EPERM) {
                *permission_denied = 1;
            }
            continue;
        }
        if (is_keyboard(fd)) {
            input->devices[input->device_count++] = fd;
        } else {
            (void)close(fd);
        }
    }
    (void)closedir(directory);
    return input->device_count;
}

static int load_symbol(void *library, const char *library_name, const char *name,
                       void *destination, size_t destination_size, Input *input)
{
    void *symbol = dlsym(library, name);

    if (symbol == NULL || destination_size != sizeof(symbol)) {
        set_error(input, "Cannot load %s function %s", library_name, name);
        return -1;
    }
    memcpy(destination, &symbol, sizeof(symbol));
    return 0;
}

#define LOAD_SYMBOL(library, library_name, member, name)                         \
    do {                                                                         \
        if (load_symbol((library), (library_name), (name), &(member),              \
                        sizeof(member), input) != 0) {                            \
            return -1;                                                           \
        }                                                                        \
    } while (0)

/* Load X11 only when evdev is unavailable, so evdev sessions do not map libX11. */
static int load_x11_functions(Input *input)
{
    input->x11_library = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (input->x11_library == NULL) {
        set_error(input, "Cannot load libX11.so.6: %s", dlerror());
        return -1;
    }
    LOAD_SYMBOL(input->x11_library, "X11", input->x11.open_display, "XOpenDisplay");
    LOAD_SYMBOL(input->x11_library, "X11", input->x11.close_display, "XCloseDisplay");
    LOAD_SYMBOL(input->x11_library, "X11", input->x11.sync, "XSync");
    LOAD_SYMBOL(input->x11_library, "X11", input->x11.free_memory, "XFree");
    return 0;
}

static int load_record_functions(Input *input)
{
    input->record_library = dlopen("libXtst.so.6", RTLD_NOW | RTLD_LOCAL);
    if (input->record_library == NULL) {
        set_error(input, "Cannot load libXtst.so.6: %s", dlerror());
        return -1;
    }
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.alloc_range,
                "XRecordAllocRange");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.create_context,
                "XRecordCreateContext");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.enable_async,
                "XRecordEnableContextAsync");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.process_replies,
                "XRecordProcessReplies");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.disable_context,
                "XRecordDisableContext");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.free_context,
                "XRecordFreeContext");
    LOAD_SYMBOL(input->record_library, "XRecord", input->record.free_data,
                "XRecordFreeData");
    return 0;
}

static void record_callback(XPointer closure, XRecordInterceptData *data)
{
    Input *input = (Input *)closure;

    if (data->category == XRecordFromServer && !data->client_swapped &&
        data->data_len >= 2 && data->data != NULL) {
        unsigned char type = data->data[0] & 0x7fU;
        unsigned char code = data->data[1];
        uint32_t time;

        memcpy(&time, data->data + 4, sizeof(time));
        if (type == KeyRelease) {
            input->last_release_code = code;
            input->last_release_time = time;
            input->release_pending = 1;
        } else if (type == KeyPress) {
            int repeated = input->release_pending &&
                           input->last_release_code == code &&
                           input->last_release_time == time;
            input->release_pending = 0;
            if (!repeated && code >= 8U && (unsigned int)(code - 8U) < KEY_CNT) {
                input->callback(input->userdata, (unsigned int)(code - 8U));
            }
        }
    }
    input->record.free_data(data);
}

static int open_x11(Input *input)
{
    XRecordClientSpec client = XRecordAllClients;
    XRecordRange *range = NULL;

    if (load_x11_functions(input) != 0 || load_record_functions(input) != 0) {
        return -1;
    }
    input->control_display = input->x11.open_display(NULL);
    input->data_display = input->x11.open_display(NULL);
    if (input->control_display == NULL || input->data_display == NULL) {
        set_error(input, "Cannot connect to the X11 display");
        return -1;
    }
    range = input->record.alloc_range();
    if (range == NULL) {
        set_error(input, "Cannot allocate an XRecord range");
        return -1;
    }
    range->device_events.first = KeyPress;
    range->device_events.last = KeyRelease;
    input->record_context = input->record.create_context(
        input->control_display, 0, &client, 1, &range, 1);
    (void)input->x11.free_memory(range);
    if (input->record_context == 0) {
        set_error(input, "Cannot create an XRecord context");
        return -1;
    }
    (void)input->x11.sync(input->control_display, False);
    if (!input->record.enable_async(input->data_display, input->record_context,
                                    record_callback, (XPointer)input)) {
        set_error(input, "Cannot enable XRecord keyboard monitoring");
        return -1;
    }
    input->backend = BACKEND_X11;
    return 0;
}

static void close_x11(Input *input)
{
    if (input->record_context != 0 && input->record.free_context != NULL) {
        if (input->record.disable_context != NULL) {
            (void)input->record.disable_context(input->control_display,
                                                input->record_context);
        }
        (void)input->record.free_context(input->control_display, input->record_context);
        if (input->x11.sync != NULL) {
            (void)input->x11.sync(input->control_display, False);
        }
        input->record_context = 0;
    }
    if (input->data_display != NULL && input->x11.close_display != NULL) {
        (void)input->x11.close_display(input->data_display);
        input->data_display = NULL;
    }
    if (input->control_display != NULL && input->x11.close_display != NULL) {
        (void)input->x11.close_display(input->control_display);
        input->control_display = NULL;
    }
    if (input->record_library != NULL) {
        (void)dlclose(input->record_library);
        input->record_library = NULL;
    }
    if (input->x11_library != NULL) {
        (void)dlclose(input->x11_library);
        input->x11_library = NULL;
    }
}

int input_open(Input **out, KeyPressCallback callback, void *userdata,
               char *error, size_t error_size)
{
    Input *input;
    int permission_denied = 0;
    size_t i;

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
    for (i = 0; i < MAX_INPUT_DEVICES; ++i) {
        input->devices[i] = -1;
    }

    if (open_evdev_keyboards(input, &permission_denied) > 0) {
        input->backend = BACKEND_EVDEV;
        *out = input;
        return 0;
    }
    if (getenv("DISPLAY") != NULL && open_x11(input) == 0) {
        *out = input;
        return 0;
    }

    if (input->error[0] == '\0') {
        if (permission_denied) {
            set_error(input, "No readable keyboard. Add your user to the input group "
                             "or run inside an X11 session");
        } else {
            set_error(input, "No supported keyboard input backend is available");
        }
    }
    if (error != NULL && error_size > 0) {
        (void)snprintf(error, error_size, "%s", input->error);
    }
    close_x11(input);
    free(input);
    return -1;
}

static int poll_evdev(Input *input, int timeout_ms)
{
    struct pollfd descriptors[MAX_INPUT_DEVICES];
    size_t indices[MAX_INPUT_DEVICES];
    nfds_t count = 0;
    size_t i;
    int ready;

    for (i = 0; i < input->device_count; ++i) {
        if (input->devices[i] >= 0) {
            descriptors[count].fd = input->devices[i];
            descriptors[count].events = POLLIN;
            descriptors[count].revents = 0;
            indices[count] = i;
            ++count;
        }
    }
    if (count == 0) {
        set_error(input, "All keyboard devices were disconnected");
        return -1;
    }
    ready = poll(descriptors, count, timeout_ms);
    if (ready < 0) {
        if (errno == EINTR) {
            return 0;
        }
        set_error(input, "Keyboard poll failed: %s", strerror(errno));
        return -1;
    }
    for (i = 0; i < count; ++i) {
        size_t device_index = indices[i];
        int fd = input->devices[device_index];

        if (descriptors[i].revents == 0) {
            continue;
        }
        if ((descriptors[i].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            (void)close(fd);
            input->devices[device_index] = -1;
            continue;
        }
        for (;;) {
            struct input_event events[16];
            ssize_t bytes = read(fd, events, sizeof(events));
            size_t event_count;
            size_t j;

            if (bytes < 0 && errno == EINTR) {
                continue;
            }
            if (bytes < 0 && errno == EAGAIN) {
                break;
            }
            if (bytes <= 0 || bytes % (ssize_t)sizeof(events[0]) != 0) {
                if (bytes < 0 && errno != EAGAIN) {
                    (void)close(fd);
                    input->devices[device_index] = -1;
                }
                break;
            }
            event_count = (size_t)bytes / sizeof(events[0]);
            for (j = 0; j < event_count; ++j) {
                if (events[j].type == EV_KEY && events[j].value == 1) {
                    input->callback(input->userdata, events[j].code);
                }
            }
        }
    }
    return 0;
}

int input_poll(Input *input, int timeout_ms)
{
    if (input->backend == BACKEND_EVDEV) {
        return poll_evdev(input, timeout_ms);
    }
    if (input->backend == BACKEND_X11) {
        struct pollfd descriptor;
        int ready;

        descriptor.fd = ConnectionNumber(input->data_display);
        descriptor.events = POLLIN;
        descriptor.revents = 0;
        ready = poll(&descriptor, 1, timeout_ms);
        if (ready < 0 && errno != EINTR) {
            set_error(input, "X11 poll failed: %s", strerror(errno));
            return -1;
        }
        if (ready > 0 && (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            set_error(input, "The X11 connection was closed");
            return -1;
        }
        if (ready > 0 && (descriptor.revents & POLLIN) != 0) {
            input->record.process_replies(input->data_display);
        }
    }
    return 0;
}

void input_close(Input *input)
{
    size_t i;

    if (input == NULL) {
        return;
    }
    for (i = 0; i < input->device_count; ++i) {
        if (input->devices[i] >= 0) {
            (void)close(input->devices[i]);
        }
    }
    close_x11(input);
    free(input);
}

const char *input_backend_name(const Input *input)
{
    if (input->backend == BACKEND_EVDEV) {
        return "evdev";
    }
    if (input->backend == BACKEND_X11) {
        return "X11";
    }
    return "none";
}

const char *input_error(const Input *input)
{
    return input->error[0] != '\0' ? input->error : "Unknown keyboard input error";
}
