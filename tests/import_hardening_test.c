/** Host regression coverage for the real cheat and ID3 parsers and menu formatting. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "menu/numeric_parse.h"
#include "menu/text_format.h"
#include "utils/cpak_size.h"

/* SDK services needed by the production parser sources on the host. */
typedef struct { size_t total, used; } heap_stats_t;
static void sys_get_heap_stats(heap_stats_t *heap) {
    heap->total = 4 * 1024 * 1024;
    heap->used = 0;
}
static void debugf(const char *fmt, ...) { (void)fmt; }
bool file_exists(char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

#include "../src/menu/datel_codes.c"
#include "../src/menu/id3_parser.c"

static void test_cheat_codes(void) {
    cheat_file_code_t code;
    parse_cheat_code_string(&code, "  80001234 FFFF Test description");
    assert(code.enabled && code.address == 0x80001234 && code.value == UINT16_MAX);
    assert(strcmp(code.description, "Test description") == 0);
    parse_cheat_code_string(&code, "0xFFFFFFFF\t0x0000");
    assert(code.enabled && code.address == UINT32_MAX && code.value == 0 && !code.description[0]);
    parse_cheat_code_string(&code, "80000000 1234 a very long description that will be truncated safely");
    assert(code.enabled && strlen(code.description) == sizeof(code.description) - 1);
    const char *invalid[] = {
        "100000000 0001", "80000000 10000", "80000000 100000000",
        "-1 0001", "80000000 -1", "80000000 +1", "80000000Z 0001",
        "80000000 10Z", "80000000", "80000000 0x", "", NULL
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        parse_cheat_code_string(&code, "80000000 1234");
        parse_cheat_code_string(&code, invalid[i]);
        assert(!code.enabled && code.address == 0 && code.value == 0 && !code.description[0]);
    }
}

static void test_cheat_file_round_trip(void) {
    char filename[] = "/tmp/n64-cheat-hardening-XXXXXX";
    int fd = mkstemp(filename);
    assert(fd >= 0);
    FILE *file = fdopen(fd, "w");
    assert(file);
    assert(fputs("80001234 FFFF Example\n: 80001238 0001 Disabled\n", file) >= 0);
    assert(fclose(file) == 0);

    assert(load_cheats_from_file(filename));
    assert(cheat_codes[0].enabled && cheat_codes[0].address == 0x80001234);
    assert(!cheat_codes[1].enabled && cheat_codes[1].address == 0x80001238);
    assert(save_cheats_to_file(filename));
    set_cheat_codes(NULL);
    assert(load_cheats_from_file(filename));
    assert(cheat_codes[0].enabled && cheat_codes[0].value == UINT16_MAX);
    assert(!cheat_codes[1].enabled && cheat_codes[1].value == 1);

    file = fopen(filename, "w");
    assert(file && fputs("80001234 100000000\n", file) >= 0);
    assert(fclose(file) == 0);
    assert(!load_cheats_from_file(filename));
    assert(cheat_codes[0].enabled && cheat_codes[0].value == UINT16_MAX);
    assert(unlink(filename) == 0);
}

static void test_track_numbers(void) {
    assert(menu_parse_track_number("01") == 1);
    assert(menu_parse_track_number(" 12 / 24 ") == 12);
    assert(menu_parse_track_number("2147483647") == INT_MAX);
    assert(menu_parse_track_number("0") == 0);
    assert(menu_parse_track_number("2147483648") == 0);
    assert(menu_parse_track_number("99999999999999999999999") == 0);
    assert(menu_parse_track_number("-1") == 0);
    assert(menu_parse_track_number("2x") == 0);
    assert(menu_parse_track_number("2/") == 0);
    assert(menu_parse_track_number("2/99999999999999999") == 0);
}

/* Create real v2.3/v2.4 tags with a title and a track frame. */
static size_t append_frame(uint8_t *tag, size_t pos, const char *id, const char *value) {
    size_t length = strlen(value) + 1;
    assert(length < 128);
    memcpy(tag + pos, id, 4);
    memset(tag + pos + 4, 0, 6);
    tag[pos + 7] = (uint8_t)length;
    tag[pos + 10] = 3; // UTF-8
    memcpy(tag + pos + 11, value, length - 1);
    return pos + 10 + length;
}

static void test_id3(void) {
    uint8_t tag[256] = { 'I','D','3',3,0,0x40 };
    tag[13] = 6; // v2.3 extended header size excludes its four-byte field
    size_t length = append_frame(tag, 20, "TIT2", "Test track");
    length = append_frame(tag, length, "TRCK", "3/12");
    tag[9] = (uint8_t)(length - 10);
    FILE *f = tmpfile();
    assert(f && fwrite(tag, 1, length, f) == length);
    assert(fseek(f, 7, SEEK_SET) == 0);
    id3_metadata_t meta;
    id3_parse(f, length, &meta, 0);
    assert(meta.has_metadata && strcmp(meta.title, "Test track") == 0 && meta.track_number == 3);
    assert(ftell(f) == 7);
    fclose(f);

    memset(&meta, 0, sizeof(meta));
    memset(tag + 10, 0xff, 4); // size + 4 must never wrap on 32-bit
    assert(!parse_id3v2(tag, length, &meta, 0));
    assert(!meta.has_metadata && !meta.track_number);

    memset(tag, 0, sizeof(tag));
    memcpy(tag, "ID3", 3);
    tag[3] = 4;
    length = append_frame(tag, 10, "TIT2", "Valid title");
    length = append_frame(tag, length, "TRCK", "99999999999999");
    tag[9] = (uint8_t)(length - 10);
    memset(&meta, 0, sizeof(meta));
    assert(parse_id3v2(tag, length, &meta, 0));
    assert(meta.track_number == 0 && strcmp(meta.title, "Valid title") == 0);
    tag[6] = 0x80; // invalid syncsafe tag length
    memset(&meta, 0, sizeof(meta));
    assert(!parse_id3v2(tag, length, &meta, 0));
    tag[6] = 0;
    tag[14] = 0x80; // invalid syncsafe frame length
    assert(!parse_id3v2(tag, length, &meta, 0));
    tag[14] = 0;
    assert(!parse_id3v2(tag, length - 1, &meta, 0)); // truncated tag
}

static void test_dates(void) {
    assert(setenv("TZ", "UTC0", 1) == 0);
    tzset();
    char date[MENU_DATETIME_CAPACITY];
    assert(strcmp(menu_format_datetime(date, sizeof(date), 0), "Thu Jan  1 00:00:00 1970\n") == 0);
    assert(strcmp(menu_format_datetime(date, sizeof(date), (time_t)-1), "Unknown\n") == 0);
    char tiny[4];
    assert(strcmp(menu_format_datetime(tiny, sizeof(tiny), 0), "Unknown\n") == 0);
    assert(tiny[0] == '\0');
    assert(strcmp(menu_format_datetime(NULL, 0, 0), "Unknown\n") == 0);
}

static void test_cpak_sizes(void) {
    assert(cpak_block_count(-1, 256) == -1);
    assert(cpak_block_count(0, 256) == -1);
    assert(cpak_block_count(255, 256) == -1);
    assert(cpak_block_count(257, 256) == -1);
    assert(cpak_block_count(256, 256) == 1);
    assert(cpak_block_count(512, 256) == 2);
    assert(cpak_block_count(32768, 32768) == 1);
    assert(cpak_block_count(32769, 32768) == -1);
    assert(cpak_block_count(32768 * 4, 32768) == 4);
    assert(cpak_block_count(256, 0) == -1);

    FILE *file = tmpfile();
    assert(file && cpak_measure_file(file) == 0);
    assert(fseek(file, 255, SEEK_SET) == 0 && fputc(0, file) == 0);
    assert(cpak_block_count(cpak_measure_file(file), 256) == 1);
    assert(ftell(file) == 0);
    fclose(file);

    int fd[2];
    assert(pipe(fd) == 0);
    FILE *stream = fdopen(fd[0], "rb");
    assert(stream && cpak_measure_file(stream) == -1);
    fclose(stream);
    close(fd[1]);
    assert(cpak_measure_file(NULL) == -1);
}

int main(void) {
    test_cheat_codes();
    test_cheat_file_round_trip();
    test_track_numbers();
    test_id3();
    test_dates();
    test_cpak_sizes();
    puts("Import hardening: cheat codes, track numbers, ID3 framing, timestamps and Controller Pak sizes passed");
    return 0;
}
