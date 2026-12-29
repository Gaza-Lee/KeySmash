#include "payload.h"

#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* A release executable is "native image" + "payload section" + "trailer".
 * The payload section is a sequence of records: u32 path length, path
 * (relative, slash-separated), u64 data length, data. The trailer is the
 * last PAYLOAD_TRAILER_SIZE bytes and mirrors the layout written by
 * tools/mkpayload.c. The format is identical on Linux, Windows, and macOS:
 * trailing data after the program image is ignored by all three loaders. */

#define PAYLOAD_TRAILER_SIZE 40
#define PAYLOAD_SECTION_MAX (64u * 1024u * 1024u)
#define PAYLOAD_FILE_MAX (16u * 1024u * 1024u)
#define PAYLOAD_PATH_MAX 200
#define PAYLOAD_PATH_PART_MAX 64
#define PAYLOAD_MARKER_NAME ".builtin-payload"
#define PAYLOAD_PATH_CAPACITY 4096

static const unsigned char payload_magic[8] = {'K', 'E', 'Y', 'S', 'N', 'D', 'P', '1'};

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

static uint32_t crc_table[256];
static int crc_table_ready;

static void crc32_init(void)
{
    uint32_t i;
    int bit;
    uint32_t value;

    for (i = 0; i < 256; ++i) {
        value = i;
        for (bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ (0xedb88320u & (0u - (value & 1u)));
        }
        crc_table[i] = value;
    }
    crc_table_ready = 1;
}

static uint32_t crc32_update(uint32_t state, const unsigned char *data, size_t size)
{
    uint32_t crc = state ^ 0xffffffffu;
    size_t i;

    if (!crc_table_ready) {
        crc32_init();
    }
    for (i = 0; i < size; ++i) {
        crc = crc_table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    }
    return crc ^ 0xffffffffu;
}

static uint32_t read_le32(const unsigned char *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static uint64_t read_le64(const unsigned char *bytes)
{
    return (uint64_t)read_le32(bytes) | ((uint64_t)read_le32(bytes + 4) << 32);
}

static int pread_exact(int fd, unsigned char *buffer, size_t size, long long offset,
                       char *error, size_t error_size)
{
    size_t done = 0;

    while (done < size) {
        ssize_t bytes = platform_pread(fd, buffer + done, size - done,
                                       offset + (long long)done);

        if (bytes < 0 && errno == EINTR) {
            continue;
        }
        if (bytes <= 0) {
            set_error(error, error_size, "Cannot read the executable: %s", strerror(errno));
            return -1;
        }
        done += (size_t)bytes;
    }
    return 0;
}

/* Reads the trailer. Sets *attached to 1 when the executable carries a valid
 * payload, to 0 when it does not, and fails for a damaged payload. */
static int trailer_read(int fd, long long file_size, uint64_t *payload_size,
                        uint64_t *file_count, uint32_t *crc, int *attached,
                        char *error, size_t error_size)
{
    unsigned char trailer[PAYLOAD_TRAILER_SIZE];
    uint64_t elf_size;

    *attached = 0;
    if (file_size < (long long)PAYLOAD_TRAILER_SIZE) {
        return 0;
    }
    if (pread_exact(fd, trailer, sizeof(trailer), file_size - (long long)sizeof(trailer), error,
                    error_size) != 0) {
        return -1;
    }
    if (memcmp(trailer, payload_magic, sizeof(payload_magic)) != 0) {
        return 0;
    }
    *payload_size = read_le64(trailer + 8);
    *file_count = read_le64(trailer + 16);
    *crc = read_le32(trailer + 24);
    elf_size = read_le64(trailer + 32);
    if (read_le32(trailer + 28) != PAYLOAD_TRAILER_SIZE ||
        *payload_size == 0 || *payload_size > PAYLOAD_SECTION_MAX ||
        elf_size + *payload_size + (uint64_t)PAYLOAD_TRAILER_SIZE != (uint64_t)file_size) {
        set_error(error, error_size, "The embedded sound packs are damaged");
        return -1;
    }
    *attached = 1;
    return 0;
}

static int ensure_directory(const char *path, char *error, size_t error_size)
{
    char copy[PAYLOAD_PATH_CAPACITY];
    char *cursor;

    if (path[0] == '\0' || strlen(path) >= sizeof(copy)) {
        set_error(error, error_size, "Invalid sound packs path");
        return -1;
    }
    strcpy(copy, path);
    for (cursor = copy + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (platform_mkdir(copy) < 0) {
                set_error(error, error_size, "Cannot create %s: %s", copy, strerror(errno));
                return -1;
            }
            *cursor = '/';
        }
    }
    if (platform_mkdir(copy) < 0) {
        set_error(error, error_size, "Cannot create %s: %s", copy, strerror(errno));
        return -1;
    }
    return 0;
}

static int directory_has_subdirectories(const char *path)
{
    DIR *directory = opendir(path);
    struct dirent *item;
    struct stat status;
    char child[PAYLOAD_PATH_CAPACITY];
    int found = 0;

    if (directory == NULL) {
        return 0;
    }
    while (!found && (item = readdir(directory)) != NULL) {
        if (item->d_name[0] == '.' ||
            snprintf(child, sizeof(child), "%s/%s", path, item->d_name) >=
                (int)sizeof(child)) {
            continue;
        }
        if (stat(child, &status) == 0 && S_ISDIR(status.st_mode)) {
            found = 1;
        }
    }
    (void)closedir(directory);
    return found;
}

static int marker_path(char *path, size_t size, const char *packs_dir)
{
    if (snprintf(path, size, "%s/%s", packs_dir, PAYLOAD_MARKER_NAME) >= (int)size) {
        return -1;
    }
    return 0;
}

/* 0 = no marker, 1 = marker from a different payload, 2 = current payload. */
static int marker_state(const char *packs_dir, uint32_t crc)
{
    char path[PAYLOAD_PATH_CAPACITY];
    FILE *file;
    char line[64];
    unsigned int stored = 0;

    if (marker_path(path, sizeof(path), packs_dir) != 0) {
        return 0;
    }
    file = fopen(path, "r");
    if (file == NULL) {
        return 0;
    }
    if (fgets(line, sizeof(line), file) == NULL || sscanf(line, "crc32=%x", &stored) != 1) {
        (void)fclose(file);
        return 0;
    }
    (void)fclose(file);
    return stored == crc ? 2 : 1;
}

static int marker_write(const char *packs_dir, uint32_t crc, char *error, size_t error_size)
{
    char path[PAYLOAD_PATH_CAPACITY];
    char temporary[PAYLOAD_PATH_CAPACITY];
    char parent[PAYLOAD_PATH_CAPACITY];
    int descriptor;

    if (marker_path(path, sizeof(path), packs_dir) != 0 ||
        snprintf(parent, sizeof(parent), "%s", packs_dir) >= (int)sizeof(parent) ||
        snprintf(temporary, sizeof(temporary), "%s/.%s.%ld.tmp", parent,
                 PAYLOAD_MARKER_NAME, (long)getpid()) >= (int)sizeof(temporary)) {
        set_error(error, error_size, "Built-in packs path is too long");
        return -1;
    }
    descriptor = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | PLAT_CLOEXEC | PLAT_BINARY,
                      0644);
    if (descriptor < 0) {
        set_error(error, error_size, "Cannot write the built-in packs marker: %s",
                  strerror(errno));
        return -1;
    }
    {
        char line[32];
        int length = snprintf(line, sizeof(line), "crc32=%08x\n", crc);
        size_t offset = 0;

        while (length > 0 && offset < (size_t)length) {
            ssize_t written = write(descriptor, line + offset, (size_t)length - offset);

            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                set_error(error, error_size, "Cannot write the built-in packs marker: %s",
                          strerror(errno));
                (void)close(descriptor);
                (void)unlink(temporary);
                return -1;
            }
            offset += (size_t)written;
        }
    }
    if (close(descriptor) != 0 || platform_replace_file(temporary, path) != 0) {
        set_error(error, error_size, "Cannot save the built-in packs marker: %s",
                  strerror(errno));
        (void)unlink(temporary);
        return -1;
    }
    return 0;
}

static int valid_record_path(const unsigned char *path, size_t length)
{
    size_t component = 0;
    int separators = 0;
    size_t i;

    if (length == 0 || length > PAYLOAD_PATH_MAX || path[0] == '/') {
        return 0;
    }
    for (i = 0; i <= length; ++i) {
        unsigned char value = i < length ? path[i] : (unsigned char)'/';

        if (value == '/') {
            if (component == 0) {
                return 0;
            }
            if (component == 1 && path[i - 1] == '.') {
                return 0;
            }
            if (component == 2 && path[i - 1] == '.' && path[i - 2] == '.') {
                return 0;
            }
            component = 0;
            ++separators;
        } else if ((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
                   (value >= '0' && value <= '9') || value == '-' || value == '_' ||
                   value == '.') {
            if (++component > PAYLOAD_PATH_PART_MAX) {
                return 0;
            }
        } else {
            return 0;
        }
    }
    /* At least one real separator: "pack-name/file". */
    return separators >= 2;
}

static int extract_record(const char *packs_dir, const unsigned char *path,
                          size_t path_length, const unsigned char *data,
                          size_t data_length, char *error, size_t error_size)
{
    char target[PAYLOAD_PATH_CAPACITY];
    char temporary[PAYLOAD_PATH_CAPACITY + 48];
    size_t separator = 0;
    size_t i;
    int descriptor;
    size_t offset = 0;

    for (i = 0; i < path_length; ++i) {
        if (path[i] == '/') {
            separator = i;
        }
    }
    {
        char parent[PAYLOAD_PATH_CAPACITY];
        const unsigned char *base = path + separator + 1;
        size_t base_length = path_length - separator - 1;

        if (snprintf(target, sizeof(target), "%s/%.*s", packs_dir, (int)path_length,
                     (const char *)path) >= (int)sizeof(target) ||
            snprintf(parent, sizeof(parent), "%s/%.*s", packs_dir, (int)separator,
                     (const char *)path) >= (int)sizeof(parent) ||
            snprintf(temporary, sizeof(temporary), "%s/.%.*s.%ld.tmp", parent,
                     (int)base_length, (const char *)base,
                     (long)getpid()) >= (int)sizeof(temporary)) {
            set_error(error, error_size, "Built-in packs path is too long");
            return -1;
        }
        if (ensure_directory(parent, error, error_size) != 0) {
            return -1;
        }
    }
    descriptor = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | PLAT_CLOEXEC | PLAT_BINARY,
                      0644);
    if (descriptor < 0) {
        set_error(error, error_size, "Cannot write %s: %s", target, strerror(errno));
        return -1;
    }
    while (offset < data_length) {
        ssize_t written = write(descriptor, data + offset, data_length - offset);

        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            set_error(error, error_size, "Cannot write %s: %s", target, strerror(errno));
            (void)close(descriptor);
            (void)unlink(temporary);
            return -1;
        }
        offset += (size_t)written;
    }
    if (close(descriptor) != 0 || platform_replace_file(temporary, target) != 0) {
        set_error(error, error_size, "Cannot install %s: %s", target, strerror(errno));
        (void)unlink(temporary);
        return -1;
    }
    return 0;
}

static int extract_records(const unsigned char *section, size_t size, uint64_t file_count,
                           const char *packs_dir, char *error, size_t error_size)
{
    const unsigned char *cursor = section;
    const unsigned char *end = section + size;
    uint64_t count = 0;

    while (cursor < end) {
        const unsigned char *path;
        const unsigned char *data;
        size_t path_length;
        uint64_t data_length;

        if ((size_t)(end - cursor) < 4) {
            goto damaged;
        }
        path_length = read_le32(cursor);
        cursor += 4;
        if (path_length == 0 || path_length > PAYLOAD_PATH_MAX ||
            (size_t)(end - cursor) < path_length) {
            goto damaged;
        }
        path = cursor;
        cursor += path_length;
        if ((size_t)(end - cursor) < 8) {
            goto damaged;
        }
        data_length = read_le64(cursor);
        cursor += 8;
        if (data_length > PAYLOAD_FILE_MAX || (uint64_t)(end - cursor) < data_length) {
            goto damaged;
        }
        data = cursor;
        cursor += (size_t)data_length;
        if (!valid_record_path(path, path_length)) {
            goto damaged;
        }
        if (extract_record(packs_dir, path, path_length, data, (size_t)data_length, error,
                           error_size) != 0) {
            return -1;
        }
        ++count;
    }
    if (cursor != end || count != file_count) {
        goto damaged;
    }
    return 0;

damaged:
    set_error(error, error_size, "The embedded sound packs are damaged");
    return -1;
}

static int remove_tree(const char *path, char *error, size_t error_size)
{
    DIR *directory = opendir(path);
    struct dirent *item;

    if (directory == NULL) {
        set_error(error, error_size, "Cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    while ((item = readdir(directory)) != NULL) {
        char child[PAYLOAD_PATH_CAPACITY];
        struct stat status;

        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", path, item->d_name) >=
            (int)sizeof(child)) {
            (void)closedir(directory);
            set_error(error, error_size, "Cannot remove %s: path is too long", path);
            return -1;
        }
        if (lstat(child, &status) != 0) {
            (void)closedir(directory);
            set_error(error, error_size, "Cannot inspect %s: %s", child, strerror(errno));
            return -1;
        }
        if (S_ISDIR(status.st_mode)) {
            if (remove_tree(child, error, error_size) != 0) {
                (void)closedir(directory);
                return -1;
            }
        } else if (unlink(child) != 0) {
            (void)closedir(directory);
            set_error(error, error_size, "Cannot remove %s: %s", child, strerror(errno));
            return -1;
        }
    }
    (void)closedir(directory);
    if (rmdir(path) != 0) {
        set_error(error, error_size, "Cannot remove %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

/* Removes every subdirectory of packs_dir so an updated payload drops packs
 * that no longer ship, like "make install" does. Plain files stay. */
static int remove_pack_directories(const char *packs_dir, char *error, size_t error_size)
{
    DIR *directory = opendir(packs_dir);
    struct dirent *item;
    char **names = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t i;
    int result = -1;

    if (directory == NULL) {
        return 0;
    }
    while ((item = readdir(directory)) != NULL) {
        struct stat status;
        char child[PAYLOAD_PATH_CAPACITY];
        char *copy;

        if (item->d_name[0] == '.') {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", packs_dir, item->d_name) >=
            (int)sizeof(child)) {
            set_error(error, error_size, "Cannot update %s: path is too long", packs_dir);
            goto cleanup;
        }
        if (stat(child, &status) != 0 || !S_ISDIR(status.st_mode)) {
            continue;
        }
        if (count == capacity) {
            size_t grown = capacity == 0 ? 16 : capacity * 2;
            char **moved = realloc(names, grown * sizeof(*names));

            if (moved == NULL) {
                set_error(error, error_size, "Out of memory while updating sound packs");
                goto cleanup;
            }
            names = moved;
            capacity = grown;
        }
        copy = strdup(item->d_name);
        if (copy == NULL) {
            set_error(error, error_size, "Out of memory while updating sound packs");
            goto cleanup;
        }
        names[count++] = copy;
    }
    (void)closedir(directory);
    directory = NULL;
    for (i = 0; i < count; ++i) {
        char child[PAYLOAD_PATH_CAPACITY];

        if (snprintf(child, sizeof(child), "%s/%s", packs_dir, names[i]) >=
            (int)sizeof(child)) {
            set_error(error, error_size, "Cannot update %s: path is too long", packs_dir);
            goto cleanup;
        }
        if (remove_tree(child, error, error_size) != 0) {
            goto cleanup;
        }
    }
    result = 0;

cleanup:
    if (directory != NULL) {
        (void)closedir(directory);
    }
    for (i = 0; i < count; ++i) {
        free(names[i]);
    }
    free(names);
    return result;
}

int payload_ensure_extracted(const char *packs_dir, char *error, size_t error_size)
{
    char self_path[KEYSMASH_PATH_MAX];
    int fd = -1;
    struct stat status;
    uint64_t payload_size = 0;
    uint64_t file_count = 0;
    uint32_t crc = 0;
    int attached = 0;
    int state;
    unsigned char *section = NULL;
    int result = PAYLOAD_ERROR;

    if (packs_dir == NULL || *packs_dir == '\0') {
        set_error(error, error_size, "Invalid sound packs path");
        return PAYLOAD_ERROR;
    }
    if (platform_self_path(self_path, sizeof(self_path)) != 0) {
        /* The executable cannot be located; behave like no payload. */
        return PAYLOAD_ABSENT;
    }
    fd = open(self_path, O_RDONLY | PLAT_CLOEXEC | PLAT_BINARY);
    if (fd < 0) {
        /* The executable cannot be inspected; behave like no payload. */
        return PAYLOAD_ABSENT;
    }
    if (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        (void)close(fd);
        return PAYLOAD_ABSENT;
    }
    if (trailer_read(fd, (long long)status.st_size, &payload_size, &file_count, &crc, &attached,
                     error, error_size) != 0) {
        goto cleanup;
    }
    if (!attached) {
        result = PAYLOAD_ABSENT;
        goto cleanup;
    }
    state = marker_state(packs_dir, crc);
    if (state == 2) {
        /* Already unpacked from this exact payload. */
        result = PAYLOAD_PRESENT;
        goto cleanup;
    }
    if (state == 0 && directory_has_subdirectories(packs_dir)) {
        /* The directory holds packs from "make install" or a manual copy;
         * never overwrite those. */
        result = PAYLOAD_PRESENT;
        goto cleanup;
    }
    if (ensure_directory(packs_dir, error, error_size) != 0) {
        goto cleanup;
    }
    section = malloc((size_t)payload_size);
    if (section == NULL) {
        set_error(error, error_size, "Out of memory while unpacking sound packs");
        goto cleanup;
    }
    if (pread_exact(fd, section, (size_t)payload_size,
                    (long long)status.st_size - (long long)PAYLOAD_TRAILER_SIZE -
                        (long long)payload_size,
                    error, error_size) != 0) {
        goto cleanup;
    }
    if (crc32_update(0, section, (size_t)payload_size) != crc) {
        set_error(error, error_size, "The embedded sound packs are damaged");
        goto cleanup;
    }
    if (state == 1) {
        /* Marker from another payload: refresh the built-in packs. */
        if (remove_pack_directories(packs_dir, error, error_size) != 0) {
            goto cleanup;
        }
    }
    if (extract_records(section, (size_t)payload_size, file_count, packs_dir, error,
                        error_size) != 0) {
        char reason[256];

        (void)snprintf(reason, sizeof(reason), "%s", error != NULL ? error : "");
        set_error(error, error_size,
                  "Cannot unpack the built-in sound packs: %s; remove %s and run keysmash again",
                  reason, packs_dir);
        goto cleanup;
    }
    if (marker_write(packs_dir, crc, error, error_size) != 0) {
        goto cleanup;
    }
    result = PAYLOAD_PRESENT;

cleanup:
    free(section);
    if (fd >= 0) {
        (void)close(fd);
    }
    return result;
}
