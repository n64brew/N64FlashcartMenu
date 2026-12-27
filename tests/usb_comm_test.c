/** Host regression tests for the real USB command handler, using a mock
 * transport and FatFs adapter. Nothing requires a physical flashcart. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fatfs/ff.h>
#include "menu/path.h"

#define MENU_STRUCT_H__
#define SOUND_H__
#define VIEWS_H__
#define USBHEADER_GETSIZE(header) ((header) & 0x00FFFFFF)
#define USBHEADER_GETTYPE(header) (((header) & 0xFF000000) >> 24)
enum { DATATYPE_TEXT = 1, DATATYPE_RAWBINARY = 2 };
enum { MENU_MODE_BOOT, BOOT_DEVICE_TYPE_ROM, BOOT_TV_TYPE_PASSTHROUGH };
typedef struct {
    int device_type, tv_type;
    bool detect_cic_seed, clear_rdram;
    void *cheat_list;
} boot_params_t;
typedef struct {
    int next_mode;
    boot_params_t *boot_params;
    const char *storage_prefix;
    struct { bool archive, reload; } browser;
} menu_t;

static const unsigned char *packet;
static size_t packet_length, packet_offset;
static unsigned char raw_output[16384];
static size_t raw_length;
static const unsigned char *read_data;
static size_t read_length, read_offset;
static char text_output[256];
static int open_calls, seek_calls, write_calls, close_calls;
static size_t last_write_length;
static unsigned char last_write[64];
static FSIZE_t last_offset;
static FILINFO fake_info;
static int directory_entries, directory_position;
static FRESULT close_result;
static FATFS fake_fs;

static unsigned long usb_poll(void) {
    size_t remaining = packet_length - packet_offset;
    return remaining ? ((unsigned long)DATATYPE_TEXT << 24) | remaining : 0;
}
static void usb_read(void *buffer, int size) {
    assert(size >= 0 && (size_t)size <= packet_length - packet_offset);
    memcpy(buffer, packet + packet_offset, (size_t)size);
    packet_offset += (size_t)size;
}
static void usb_purge(void) { packet_offset = packet_length; }
static char usb_write(int datatype, const void *data, int size) {
    assert(size >= 0);
    if (datatype == DATATYPE_RAWBINARY) {
        assert((size_t)size <= sizeof(raw_output) - raw_length);
        memcpy(raw_output + raw_length, data, (size_t)size);
        raw_length += (size_t)size;
    } else {
        assert(datatype == DATATYPE_TEXT && (size_t)size < sizeof(text_output));
        memcpy(text_output, data, (size_t)size);
        text_output[size] = 0;
    }
    return 1;
}
static void sound_deinit(void) {}

FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode) {
    (void)fp; (void)path; (void)mode;
    open_calls++;
    return FR_OK;
}
FRESULT f_close(FIL *fp) { (void)fp; close_calls++; return close_result; }
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br) {
    (void)fp;
    size_t count = read_length - read_offset;
    if (count > btr) count = btr;
    if (count) memcpy(buff, read_data + read_offset, count);
    read_offset += count;
    *br = (UINT)count;
    return FR_OK;
}
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw) {
    (void)fp;
    assert(btw <= sizeof(last_write));
    memcpy(last_write, buff, btw);
    last_write_length = btw;
    write_calls++;
    *bw = btw;
    return FR_OK;
}
FRESULT f_lseek(FIL *fp, FSIZE_t ofs) { (void)fp; seek_calls++; last_offset = ofs; return FR_OK; }
FRESULT f_opendir(DIR *dp, const TCHAR *path) {
    (void)dp; (void)path;
    directory_position = 0;
    return FR_OK;
}
FRESULT f_readdir(DIR *dp, FILINFO *fno) {
    (void)dp;
    if (directory_position++ < directory_entries) *fno = fake_info;
    else memset(fno, 0, sizeof(*fno));
    return FR_OK;
}
FRESULT f_closedir(DIR *dp) { (void)dp; return FR_OK; }
FRESULT f_stat(const TCHAR *path, FILINFO *fno) { (void)path; *fno = fake_info; return FR_OK; }
FRESULT f_mkdir(const TCHAR *path) { (void)path; return FR_OK; }
FRESULT f_unlink(const TCHAR *path) { (void)path; return FR_OK; }
FRESULT f_rename(const TCHAR *old_path, const TCHAR *new_path) { (void)old_path; (void)new_path; return FR_OK; }
FRESULT f_getfree(const TCHAR *path, DWORD *nclst, FATFS **fatfs) {
    (void)path; *nclst = 5; *fatfs = &fake_fs; return FR_OK;
}

#pragma GCC diagnostic push
// Existing command callbacks share an interface even if they do not use menu.
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../src/menu/usb_comm.c"
#pragma GCC diagnostic pop
#include "menu/text_format.h"

static void set_packet(const void *data, size_t size) {
    packet = data;
    packet_length = size;
    packet_offset = 0;
    raw_length = 0;
    read_data = NULL;
    read_length = read_offset = 0;
    text_output[0] = 0;
    open_calls = seek_calls = write_calls = close_calls = 0;
    last_write_length = 0;
    close_result = FR_OK;
}

#define SEND(m, literal) do { set_packet(literal, sizeof(literal)); usb_comm_poll(m); } while (0)

static void test_decimal_and_tokens(void) {
    uint64_t value = 42;
    assert(usb_comm_parse_number("0", &value) && value == 0);
    assert(usb_comm_parse_number("18446744073709551615", &value) && value == UINT64_MAX);
    const char *bad[] = { "", "-1", "+1", " 1", "1 ", "1a", "18446744073709551616" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(!usb_comm_parse_number(bad[i], &value) && value == UINT64_MAX);
    }
    set_packet("123", sizeof("123"));
    assert(usb_comm_read_number(&value)); // NUL is not a numeric delimiter.
    set_packet("123 ", sizeof("123 "));
    assert(!usb_comm_read_number(&value) && value == 123);

    char token[4];
    set_packet("abc", sizeof("abc"));
    assert(!usb_comm_read_string(token, sizeof(token), '\0') && strcmp(token, "abc") == 0);
    set_packet("abcd", sizeof("abcd"));
    assert(usb_comm_read_string(token, sizeof(token), '\0') && strcmp(token, "abc") == 0);
    const unsigned char utf8[] = {0xc3, 0xa9, 0};
    set_packet(utf8, sizeof(utf8));
    assert(!usb_comm_read_string(token, sizeof(token), '\0') && memcmp(token, utf8, sizeof(utf8)) == 0);
    set_packet("ab", 2);
    assert(usb_comm_read_string(token, sizeof(token), '\0') && strcmp(token, "ab") == 0);
    set_packet("", 0);
    assert(usb_comm_read_string(token, 0, '\0'));
}

static void test_usb_file_commands(void) {
    menu_t m = {0};
    SEND(&m, "get-file:1 -1 2 file");
    assert(open_calls == 0 && strstr(text_output, "get-file:1:error:"));
    SEND(&m, "get-file:2 18446744073709551616 1 file");
    assert(open_calls == 0 && strstr(text_output, "get-file:2:error:"));
    SEND(&m, "put-file:3 +0 file");
    assert(open_calls == 0 && strstr(text_output, "put-file:3:error:"));
    SEND(&m, "put-file:4 18446744073709551615 file\0x");
    assert(open_calls == 0 && strstr(text_output, "put-file:4:error:"));

    SEND(&m, "get-file:5 12 3 file");
    assert(open_calls == 1 && seek_calls == 1 && last_offset == 12 && close_calls == 1);
    assert(strcmp(text_output, "get-file:5:ok\n") == 0);
    assert(raw_length == 0);

    static const unsigned char download[] = {0x00, 0x7f, 0xff};
    static const char request_download[] = "get-file:9 12 3 file";
    set_packet(request_download, sizeof(request_download));
    read_data = download;
    read_length = sizeof(download);
    usb_comm_poll(&m);
    assert(open_calls == 1 && seek_calls == 1 && last_offset == 12 && close_calls == 1);
    assert(write_calls == 0 && read_offset == sizeof(download));
    assert(strcmp(text_output, "get-file:9:ok\n") == 0);
    assert(raw_length == sizeof(download) && memcmp(raw_output, download, raw_length) == 0);

    static const char upload[] = "put-file:6 0 file\0xyz";
    set_packet(upload, sizeof(upload) - 1);
    usb_comm_poll(&m);
    assert(open_calls == 1 && seek_calls == 1 && write_calls == 1 && close_calls == 1);
    assert(strcmp(text_output, "put-file:6:ok\n") == 0);
    assert(last_write_length == 3 && memcmp(last_write, "xyz", 3) == 0);

    set_packet("get-file:8 0 1 file", sizeof("get-file:8 0 1 file"));
    close_result = FR_DISK_ERR;
    usb_comm_poll(&m);
    assert(close_calls == 1 && strstr(text_output, "get-file:8:error:"));

    m.browser.archive = true;
    SEND(&m, "put-file:7 0 file\0xyz");
    assert(open_calls == 0 && strstr(text_output, "put-file:7:error:"));
}

static void assert_file(const char *path, const char *expected) {
    FILE *f = fopen(path, "rb");
    assert(f);
    char buffer[32] = {0};
    size_t size = fread(buffer, 1, sizeof(buffer), f);
    assert(fclose(f) == 0);
    assert(size == strlen(expected) && memcmp(buffer, expected, size) == 0);
}

static void test_legacy_upload_preserves_file(void) {
    char directory[] = "/tmp/n64-usb-hardening-XXXXXX";
    assert(mkdtemp(directory));
    char filename[128];
    snprintf(filename, sizeof(filename), "%s/target.bin", directory);
    FILE *f = fopen(filename, "wb");
    assert(f && fwrite("keep", 1, 4, f) == 4 && fclose(f) == 0);
    menu_t m = { .storage_prefix = directory };

    SEND(&m, "send-file target.bin @-1@");
    assert_file(filename, "keep");
    assert(strstr(text_output, "Invalid file length"));
    SEND(&m, "send-file target.bin @abc@");
    assert_file(filename, "keep");
    SEND(&m, "send-file target.bin @4194305@");
    assert_file(filename, "keep");
    assert(strstr(text_output, "File size too big"));
    SEND(&m, "send-file target.bin @5@abc");
    assert_file(filename, "keep");
    assert(strstr(text_output, "Incomplete file data"));

    m.browser.archive = true;
    SEND(&m, "send-file target.bin @3@xyz");
    assert_file(filename, "keep");
    m.browser.archive = false;
    SEND(&m, "send-file target.bin @3@xyz");
    assert_file(filename, "xyz");
    SEND(&m, "send-file target.bin @0@");
    assert_file(filename, "");

    assert(unlink(filename) == 0 && rmdir(directory) == 0);
}

static void test_usb_formatting(void) {
    menu_t m = {0};
    memset(&fake_info, 0, sizeof(fake_info));
    memset(fake_info.fname, 'a', sizeof(fake_info.fname) - 1);
    fake_info.fsize = (FSIZE_t)-1;
    fake_info.fattrib = 255;
    fake_info.fdate = fake_info.ftime = UINT16_MAX;

    char line[sizeof(fake_info.fname) + 64];
    int expected = format_entry(line, sizeof(line), &fake_info);
    assert(expected > 0 && (size_t)expected == strlen(line));
    char tiny[8];
    assert(format_entry(tiny, sizeof(tiny), &fake_info) == -1);
    assert(format_entry(tiny, 0, &fake_info) == -1);
    assert(format_entry(line, (size_t)expected, &fake_info) == -1);
    assert(format_entry(line, (size_t)expected + 1, &fake_info) == expected);
    SEND(&m, "stat:1 file");
    assert(raw_length == (size_t)expected && memcmp(raw_output, line, raw_length) == 0);
    assert(strcmp(text_output, "stat:1:ok\n") == 0);
    directory_entries = 17;
    SEND(&m, "list-dir:2 /");
    assert(raw_length == (size_t)expected * 17);
    for (int i = 0; i < directory_entries; i++)
        assert(memcmp(raw_output + i * expected, line, (size_t)expected) == 0);
    assert(strcmp(text_output, "list-dir:2:ok\n") == 0);

    memset(fake_info.fname, 'x', sizeof(fake_info.fname)); // no terminator
    assert(format_entry(line, sizeof(line), &fake_info) == -1);
    SEND(&m, "stat:3 file");
    assert(raw_length == 0 && strstr(text_output, "stat:3:error:"));
    SEND(&m, "list-dir:4 /");
    assert(raw_length == 0 && strstr(text_output, "list-dir:4:error:"));

    fake_fs.n_fatent = 12;
    fake_fs.csize = 1;
    SEND(&m, "free-space:5");
    assert(strcmp(text_output, "free-space:5:ok\n") == 0);
    assert(raw_length == strlen("5120 2560\n") && memcmp(raw_output, "5120 2560\n", raw_length) == 0);
    // Long request IDs must be echoed without truncation or reading past the buffer.
    char max_request[MAX_REQUEST_LENGTH];
    memset(max_request, 'x', sizeof(max_request) - 1);
    max_request[sizeof(max_request) - 1] = 0;
    set_packet("", 0);
    memcpy(request, max_request, sizeof(request));
    usb_comm_send_result(FR_INVALID_PARAMETER);
    assert(strncmp(text_output, max_request, sizeof(max_request) - 1) == 0);
    assert(strstr(text_output, ":error:"));

    fake_fs.n_fatent = 1;
    SEND(&m, "free-space:6");
    assert(raw_length == 0 && strstr(text_output, "free-space:6:error:"));
}

static void test_menu_formatting(void) {
    char buffer[26];
    assert(menu_format_file_size(buffer, sizeof(buffer), -1) == 7 && strcmp(buffer, "unknown") == 0);
    assert(menu_format_file_size(buffer, sizeof(buffer), 0) == 5 && strcmp(buffer, "empty") == 0);
    assert(menu_format_file_size(buffer, sizeof(buffer), 8191) == 6 && strcmp(buffer, "8191 B") == 0);
    assert(menu_format_file_size(buffer, sizeof(buffer), 8192) == 4 && strcmp(buffer, "8 kB") == 0);
    assert(menu_format_file_size(buffer, sizeof(buffer), 4194304) == 4 && strcmp(buffer, "4 MB") == 0);
    assert(menu_format_file_size(buffer, 16, INT64_MAX) == 13 && strcmp(buffer, "8589934591 GB") == 0);
    volatile size_t small_capacity = 3;
    assert(menu_format_file_size(buffer, small_capacity, 8192) == -1);
    assert(menu_format_file_size(buffer, 0, 0) == -1);

    assert(setenv("TZ", "UTC0", 1) == 0);
    tzset();
    assert(menu_format_cpak_timestamp(buffer, sizeof(buffer), 0) == 17 && strcmp(buffer, "1970-01-01_000000") == 0);
    assert(menu_format_cpak_timestamp(buffer, 17, 0) == -1);
    assert(menu_format_cpak_timestamp(buffer, 0, 0) == -1);
    assert(menu_format_cpak_timestamp(buffer, sizeof(buffer), (time_t)-1) == -1);
}

int main(void) {
    test_decimal_and_tokens();
    test_usb_file_commands();
    test_legacy_upload_preserves_file();
    test_usb_formatting();
    test_menu_formatting();
    puts("USB and menu hardening: numeric/token boundaries, malformed uploads, formatting and timestamp tests passed");
    return 0;
}
