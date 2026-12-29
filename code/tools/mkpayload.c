/* Appends the built-in sound packs to a keysmash executable.
 *
 * Usage: mkpayload INPUT OUTPUT PACKS_ROOT PACK [PACK...]
 *
 * Writes OUTPUT as a copy of INPUT (the stripped executable) followed by a
 * payload section holding every file under PACKS_ROOT/PACK and a 40-byte
 * trailer. The trailer layout must mirror src/payload.c:
 *
 *   offset 0   8 bytes  magic "KEYSNDP1"
 *   offset 8   u64      payload section size
 *   offset 16  u64      file count
 *   offset 24  u32      CRC32 of the payload section
 *   offset 28  u32      trailer size (40)
 *   offset 32  u64      INPUT size (ELF image size)
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define PAYLOAD_TRAILER_SIZE 40
#define PAYLOAD_SECTION_MAX (64u * 1024u * 1024u)
#define PAYLOAD_FILE_MAX (16u * 1024u * 1024u)
#define PAYLOAD_PATH_MAX 200
#define PAYLOAD_PATH_PART_MAX 64

static const unsigned char payload_magic[8] = {'K', 'E', 'Y', 'S', 'N', 'D', 'P', '1'};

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

static void write_le32(unsigned char *bytes, uint32_t value)
{
    bytes[0] = (unsigned char)(value & 0xffu);
    bytes[1] = (unsigned char)((value >> 8) & 0xffu);
    bytes[2] = (unsigned char)((value >> 16) & 0xffu);
    bytes[3] = (unsigned char)((value >> 24) & 0xffu);
}

static void write_le64(unsigned char *bytes, uint64_t value)
{
    write_le32(bytes, (uint32_t)(value & 0xffffffffu));
    write_le32(bytes + 4, (uint32_t)((value >> 32) & 0xffffffffu));
}

static void die(const char *format, ...)
{
    va_list args;

    va_start(args, format);
    (void)fprintf(stderr, "mkpayload: ");
    (void)vfprintf(stderr, format, args);
    (void)fputc('\n', stderr);
    va_end(args);
    exit(1);
}

static int valid_name_byte(unsigned char value)
{
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '-' || value == '_' || value == '.';
}

static void check_pack_name(const char *name)
{
    const unsigned char *cursor = (const unsigned char *)name;
    size_t length = strlen(name);
    size_t i;

    if (length == 0 || length > PAYLOAD_PATH_PART_MAX) {
        die("invalid pack name \"%s\"", name);
    }
    for (i = 0; i < length; ++i) {
        if (!valid_name_byte(cursor[i])) {
            die("invalid character in pack name \"%s\"", name);
        }
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        die("invalid pack name \"%s\"", name);
    }
}

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} PathList;

static void path_list_push(PathList *list, char *item)
{
    if (list->count == list->capacity) {
        size_t grown = list->capacity == 0 ? 64 : list->capacity * 2;
        char **moved = realloc(list->items, grown * sizeof(*list->items));

        if (moved == NULL) {
            die("out of memory");
        }
        list->items = moved;
        list->capacity = grown;
    }
    list->items[list->count++] = item;
}

static int compare_paths(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

static void collect_files(const char *root, const char *prefix, PathList *out)
{
    DIR *directory = opendir(root);
    struct dirent *item;

    if (directory == NULL) {
        die("cannot open %s: %s", root, strerror(errno));
    }
    while ((item = readdir(directory)) != NULL) {
        char child[4096];
        struct stat status;

        if (item->d_name[0] == '.') {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", root, item->d_name) >=
            (int)sizeof(child)) {
            die("path is too long: %s/%s", root, item->d_name);
        }
        if (lstat(child, &status) != 0) {
            die("cannot inspect %s: %s", child, strerror(errno));
        }
        if (S_ISDIR(status.st_mode)) {
            char nested[4096];

            if (snprintf(nested, sizeof(nested), "%s/%s", prefix, item->d_name) >=
                (int)sizeof(nested)) {
                die("path is too long: %s/%s", prefix, item->d_name);
            }
            collect_files(child, nested, out);
            continue;
        }
        if (!S_ISREG(status.st_mode)) {
            die("not a regular file: %s", child);
        }
        {
            char relative[4 + PAYLOAD_PATH_MAX];
            char *copy;

            if (snprintf(relative, sizeof(relative), "%s/%s", prefix, item->d_name) >=
                (int)sizeof(relative)) {
                die("path is too long: %s/%s", prefix, item->d_name);
            }
            copy = strdup(relative);
            if (copy == NULL) {
                die("out of memory");
            }
            path_list_push(out, copy);
        }
    }
    (void)closedir(directory);
}

static void copy_input(FILE *output, const char *input_path, uint64_t *elf_size)
{
    unsigned char buffer[65536];
    int input = open(input_path, O_RDONLY);
    ssize_t bytes;

    if (input < 0) {
        die("cannot open %s: %s", input_path, strerror(errno));
    }
    *elf_size = 0;
    for (;;) {
        bytes = read(input, buffer, sizeof(buffer));
        if (bytes < 0 && errno == EINTR) {
            continue;
        }
        if (bytes < 0) {
            die("cannot read %s: %s", input_path, strerror(errno));
        }
        if (bytes == 0) {
            break;
        }
        if (fwrite(buffer, 1, (size_t)bytes, output) != (size_t)bytes) {
            die("cannot write output: %s", strerror(errno));
        }
        *elf_size += (uint64_t)bytes;
    }
    (void)close(input);
}

static void write_record(FILE *output, const char *packs_root, const char *relative,
                         uint64_t *payload_size, uint32_t *crc, uint64_t *count)
{
    char source[4096];
    unsigned char header[4 + PAYLOAD_PATH_MAX + 8];
    unsigned char buffer[65536];
    struct stat status;
    int input = -1;
    size_t name_length = strlen(relative);
    uint64_t remaining;
    size_t header_size;

    if (snprintf(source, sizeof(source), "%s/%s", packs_root, relative) >=
        (int)sizeof(source)) {
        die("path is too long: %s/%s", packs_root, relative);
    }
    if (stat(source, &status) != 0) {
        die("cannot inspect %s: %s", source, strerror(errno));
    }
    if (!S_ISREG(status.st_mode) || (uint64_t)status.st_size > PAYLOAD_FILE_MAX) {
        die("not a pack file (or too large): %s", source);
    }
    write_le32(header, (uint32_t)name_length);
    memcpy(header + 4, relative, name_length);
    write_le64(header + 4 + name_length, (uint64_t)status.st_size);
    header_size = 4 + name_length + 8;
    if (fwrite(header, 1, header_size, output) != header_size) {
        die("cannot write output: %s", strerror(errno));
    }
    *crc = crc32_update(*crc, header, header_size);
    *payload_size += (uint64_t)header_size;

    input = open(source, O_RDONLY);
    if (input < 0) {
        die("cannot open %s: %s", source, strerror(errno));
    }
    remaining = (uint64_t)status.st_size;
    while (remaining > 0) {
        ssize_t bytes = read(input, buffer, sizeof(buffer));

        if (bytes < 0 && errno == EINTR) {
            continue;
        }
        if (bytes <= 0) {
            die("file changed while reading: %s", source);
        }
        if (fwrite(buffer, 1, (size_t)bytes, output) != (size_t)bytes) {
            die("cannot write output: %s", strerror(errno));
        }
        *crc = crc32_update(*crc, buffer, (size_t)bytes);
        *payload_size += (uint64_t)bytes;
        remaining -= (uint64_t)bytes;
    }
    (void)close(input);
    ++*count;
}

int main(int argc, char **argv)
{
    const char *input_path;
    const char *output_path;
    const char *packs_root;
    FILE *output;
    unsigned char trailer[PAYLOAD_TRAILER_SIZE];
    PathList files = {NULL, 0, 0};
    struct stat input_status;
    uint64_t payload_size = 0;
    uint64_t file_count = 0;
    uint64_t elf_size = 0;
    uint32_t crc = 0;
    size_t i;

    if (argc < 5) {
        (void)fprintf(stderr, "Usage: mkpayload INPUT OUTPUT PACKS_ROOT PACK [PACK...]\n");
        return 2;
    }
    input_path = argv[1];
    output_path = argv[2];
    packs_root = argv[3];
    if (strcmp(input_path, output_path) == 0) {
        die("INPUT and OUTPUT must be different files");
    }
    if (stat(input_path, &input_status) != 0) {
        die("cannot inspect %s: %s", input_path, strerror(errno));
    }
    for (i = 4; i < (size_t)argc; ++i) {
        char root[4096];

        check_pack_name(argv[i]);
        if (snprintf(root, sizeof(root), "%s/%s", packs_root, argv[i]) >= (int)sizeof(root)) {
            die("path is too long: %s/%s", packs_root, argv[i]);
        }
        collect_files(root, argv[i], &files);
    }
    if (files.count == 0) {
        die("no files found under %s", packs_root);
    }
    qsort(files.items, files.count, sizeof(*files.items), compare_paths);

    output = fopen(output_path, "wb");
    if (output == NULL) {
        die("cannot create %s: %s", output_path, strerror(errno));
    }
    copy_input(output, input_path, &elf_size);
    for (i = 0; i < files.count; ++i) {
        write_record(output, packs_root, files.items[i], &payload_size, &crc, &file_count);
    }
    if (payload_size > PAYLOAD_SECTION_MAX) {
        (void)fclose(output);
        (void)remove(output_path);
        die("payload is larger than %u bytes", PAYLOAD_SECTION_MAX);
    }
    memcpy(trailer, payload_magic, sizeof(payload_magic));
    write_le64(trailer + 8, payload_size);
    write_le64(trailer + 16, file_count);
    write_le32(trailer + 24, crc);
    write_le32(trailer + 28, PAYLOAD_TRAILER_SIZE);
    write_le64(trailer + 32, elf_size);
    if (fwrite(trailer, 1, sizeof(trailer), output) != sizeof(trailer) ||
        fclose(output) != 0) {
        (void)remove(output_path);
        die("cannot finish %s: %s", output_path, strerror(errno));
    }
    if (chmod(output_path, input_status.st_mode & 07777) != 0) {
        (void)remove(output_path);
        die("cannot make %s executable: %s", output_path, strerror(errno));
    }
    for (i = 0; i < files.count; ++i) {
        free(files.items[i]);
    }
    free(files.items);
    (void)printf("mkpayload: %llu files, %llu bytes of packs, crc32 %08x\n",
                 (unsigned long long)file_count, (unsigned long long)payload_size, crc);
    return 0;
}
