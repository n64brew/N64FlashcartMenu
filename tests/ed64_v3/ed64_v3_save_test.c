/* Runs the real V3 save driver, state file and INI code against a simulated cart and a
 * temporary folder that stands in for the SD card, with injected card errors. */
#include <acutest.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fatfs/ff.h>
#include <rdk.h>

#define FA_WRITE 2
#define FA_CREATE_ALWAYS 8
#define scratch_malloc malloc
#define scratch_free free
#define wait_ms(ms) ((void) (ms))

static inline void debugf (const char *format, ...) { (void) format; }

FRESULT f_write (FIL *file, const void *buffer, UINT bytes, UINT *written);
FRESULT f_unlink (const char *path);
FRESULT f_rename (const char *from, const char *to);

static uint32_t dom2[4];
#define PI_DOM2_LAT (&dom2[0])
#define PI_DOM2_PWD (&dom2[1])
#define PI_DOM2_PGS (&dom2[2])
#define PI_DOM2_RLS (&dom2[3])

#define ROOT_TEMPLATE "/tmp/ed64_v3_save_XXXXXX"

static char root[] = ROOT_TEMPLATE;
static bool state_read_fails, state_write_fails, replace_fails;

static FILE *sd_fopen (const char *path, const char *mode);
#define fopen sd_fopen
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../src/menu/ini_parser.c"
#include "../../src/flashcart/ed64/ed64_pseudo_state.c"
#include "../../src/flashcart/ed64/ed64_v3.c"
#pragma GCC diagnostic pop
#undef fopen

#define SAVE_SIZE KiB(32)
#define PATH_A "sd:/A.sav"
#define PATH_B "sd:/B.sav"

static uint8_t cart_ram[KiB(128)];

/* ---- SD card ---- */

static const char *host_path (const char *path) {
    static char full[4][2048];
    static int n;
    char *out = full[n++ & 3];
    snprintf(out, sizeof(full[0]), "%s/%s", root, strip_fs_prefix((char *) path) + 1);
    return out;
}

static bool is_state (const char *path) {
    return strstr(path, "ed64_v3_state.ini") != NULL;
}

static FILE *sd_fopen (const char *path, const char *mode) {
    if (is_state(path) && ((mode[0] == 'r') ? state_read_fails : state_write_fails)) {
        errno = EIO;
        return NULL;
    }
    return fopen(host_path(path), mode);
}

char *strip_fs_prefix (char *path) {
    char *p = strstr(path, ":/");
    return p ? p + 1 : path;
}
bool file_exists (char *path) { return access(host_path(path), F_OK) == 0; }
bool directory_create (char *path) { mkdir(host_path(path), 0700); return false; }

FRESULT f_stat (const char *path, FILINFO *info) {
    (void) info;
    if (is_state(path) && state_read_fails) { return FR_DISK_ERR; }
    return file_exists((char *) path) ? FR_OK : FR_NO_FILE;
}
FRESULT f_open (FIL *file, const char *path, uint8_t mode) {
    FILE *f = fopen(host_path(path), (mode & FA_WRITE) ? "wb" : "rb");
    if (!f) { return FR_NO_FILE; }
    fseek(f, 0, SEEK_END);
    file->obj.fs = (FATFS *) f;
    file->obj.objsize = ftell(f);
    rewind(f);
    return FR_OK;
}
FRESULT f_read (FIL *file, void *buffer, UINT bytes, UINT *read) {
    *read = fread(buffer, 1, bytes, (FILE *) file->obj.fs);
    return FR_OK;
}
FRESULT f_write (FIL *file, const void *buffer, UINT bytes, UINT *written) {
    *written = fwrite(buffer, 1, bytes, (FILE *) file->obj.fs);
    return FR_OK;
}
FRESULT f_close (FIL *file) { return fclose((FILE *) file->obj.fs) ? FR_DISK_ERR : FR_OK; }
FRESULT f_unlink (const char *path) { return remove(host_path(path)) ? FR_NO_FILE : FR_OK; }
FRESULT f_rename (const char *from, const char *to) {
    if (replace_fails && strstr(from, ".tmp")) { return FR_DISK_ERR; }
    return rename(host_path(from), host_path(to)) ? FR_DISK_ERR : FR_OK;
}

/* ---- Cart: only the save RAM matters here ---- */

static uint8_t *cart_at (void *address, size_t length) {
    uintptr_t offset = (uintptr_t) address - SAVE_ADDRESS;
    return (offset + length <= sizeof(cart_ram)) ? &cart_ram[offset] : NULL;
}
void pi_dma_read_data (void *src, void *dst, size_t length) {
    uint8_t *ram = cart_at(src, length);
    if (ram) { memcpy(dst, ram, length); } else { memset(dst, 0, length); }
}
void pi_dma_write_data (void *src, void *dst, size_t length) {
    uint8_t *ram = cart_at(dst, length);
    if (ram) { memcpy(ram, src, length); }
}
void dma_wait (void) { }

static flashcart_t xseries;
flashcart_t *ed64_xseries_get_flashcart (void) { return &xseries; }
bool ed64_v3_clock_read (time_t *time) { (void) time; return false; }
bool ed64_v3_clock_write (time_t time) { (void) time; return false; }
int hook_rtc_calls (rtc_hooks_t *hooks) { (void) hooks; return 0; }
int unhook_rtc_calls (rtc_hooks_t *hooks) { (void) hooks; return 0; }
bool flashram_init (void *type, void *id) { (void) type; (void) id; return false; }
int flashram_read (void *data, size_t offset, size_t size) { (void) data; (void) offset; (void) size; return 0; }
int flashram_write (const void *data, size_t offset, size_t size) { (void) data; (void) offset; (void) size; return 0; }
void joybus_exec_cmd (int port, size_t send_len, size_t recv_len, const void *send, void *recv) {
    (void) port; (void) send_len; (void) recv_len; (void) send; (void) recv;
}

/* ---- Helpers ---- */

static void put_save (const char *path, uint8_t seed) {
    FILE *f = fopen(host_path(path), "wb");
    TEST_ASSERT(f != NULL);
    for (size_t i = 0; i < SAVE_SIZE; i++) { fputc((uint8_t) (seed + i), f); }
    fclose(f);
}
static bool file_is (const char *path, uint8_t seed, uint8_t step) {
    FILE *f = fopen(host_path(path), "rb");
    if (!f) { return false; }
    bool ok = true;
    for (size_t i = 0; i < SAVE_SIZE; i++) { ok &= (fgetc(f) == (uint8_t) (seed + (i * step))); }
    ok &= (fgetc(f) == EOF);
    fclose(f);
    return ok;
}
static bool save_is (const char *path, uint8_t seed) { return file_is(path, seed, 1); }
static bool cart_is (uint8_t seed) {
    bool ok = true;
    for (size_t i = 0; i < SAVE_SIZE; i++) { ok &= (cart_ram[i] == (uint8_t) (seed + i)); }
    return ok;
}
static void play (uint8_t seed) {
    for (size_t i = 0; i < SAVE_SIZE; i++) { cart_ram[i] = (uint8_t) (seed + i); }
}
static void restart (void) {
    ed64_pseudo_state_free(&pending);
    memset(&pending, 0, sizeof(pending));
    ed64_v3_init();
}
static bool load (char *path) {
    ed64_v3_set_save_type(FLASHCART_SAVE_TYPE_SRAM_256KBIT);
    return ed64_v3_load_save(path) == FLASHCART_OK;
}
static void cleanup (void) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd)) { }
}
/* A was loaded and has new progress (seed 2) in the cart. Its file still holds seed 1. */
static void setup (void) {
    static bool used;
    // All tests share one process when it runs in a debugger.
    if (used) {
        cleanup();
        strcpy(root, ROOT_TEMPLATE);
    } else {
        atexit(cleanup);
        used = true;
    }
    TEST_ASSERT(mkdtemp(root) != NULL);
    put_save(PATH_A, 1);
    put_save(PATH_B, 100);
    restart();
    TEST_ASSERT(load(PATH_A));
    TEST_ASSERT(cart_is(1));
    play(2);
}

/* ---- Tests ---- */

static void test_normal_cycle (void) {
    setup();
    restart();
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(save_is(PATH_A ".bak", 1));
    TEST_CHECK(load(PATH_B));
    TEST_CHECK(cart_is(100));
    restart();
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(save_is(PATH_B, 100));
}

static void test_state_unreadable (void) {
    setup();
    state_read_fails = true;
    restart();
    TEST_CHECK(!load(PATH_B));
    TEST_MSG("another game's save was loaded while it was unknown if one was pending");
    TEST_CHECK(cart_is(2));
    state_read_fails = false;
    // Recovers without a restart once the card can be read.
    TEST_CHECK(load(PATH_B));
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(cart_is(100));
}

static void test_state_clear_fails (void) {
    setup();
    state_write_fails = true;
    restart();
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(!load(PATH_B));
    TEST_CHECK(!load(PATH_B));
    TEST_CHECK(cart_is(2));
    restart();
    TEST_CHECK(save_is(PATH_A, 2));
    state_write_fails = false;
    TEST_CHECK(load(PATH_B));
    restart();
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(save_is(PATH_B, 100));
}

static void test_state_set_fails (void) {
    setup();
    restart();
    state_write_fails = true;
    TEST_CHECK(!load(PATH_B));
    // The state file may name B now, so the cart must keep B's save until it is confirmed.
    TEST_CHECK(!load(PATH_A));
    TEST_CHECK(cart_is(100));
    state_write_fails = false;
    TEST_CHECK(load(PATH_A));
    TEST_CHECK(cart_is(2));
    TEST_CHECK(save_is(PATH_B, 100));
}

static void test_path_length (void) {
    char path[400], dir[256];
    for (int length = ED64_PSEUDO_STATE_PATH_MAX; length <= ED64_PSEUDO_STATE_PATH_MAX + 1; length++) {
        setup();
        restart();
        play(7);
        strcpy(path, "sd:/");
        memset(path + 4, 'd', 120);
        strcpy(path + 124, "/");
        snprintf(dir, sizeof(dir), "%.124s", path);
        mkdir(host_path(dir), 0700);
        memset(path + 125, 'f', length - 125);
        path[length] = '\0';
        put_save(path, 50);
        bool fits = (length <= ED64_PSEUDO_STATE_PATH_MAX);
        TEST_CHECK(load(path) == fits);
        TEST_CHECK(cart_is(fits ? 50 : 7));
        TEST_MSG("length %d", length);
    }
}

static void test_state_path_missing (void) {
    setup();
    ed64_pseudo_state_free(&pending);
    memset(&pending, 0, sizeof(pending));
    pending_known = false;
    // As if there was no memory for the path.
    free(ed64_pseudo_state_path);
    ed64_pseudo_state_path = NULL;
    TEST_CHECK(!load(PATH_B));
    TEST_CHECK(cart_is(2));
}

static void test_blank_save (void) {
    static const uint8_t erased[] = { 0x00, 0xAA, 0xFF };
    for (size_t i = 0; i < sizeof(erased); i++) {
        setup();
        memset(cart_ram, erased[i], sizeof(cart_ram));
        restart();
        TEST_CHECK(save_is(PATH_A, 1));
        TEST_MSG("erased to %02X", erased[i]);
    }
    setup();
    memset(cart_ram, 0x11, sizeof(cart_ram));
    restart();
    TEST_CHECK(file_is(PATH_A, 0x11, 0));
    TEST_CHECK(save_is(PATH_A ".bak", 1));
}

static void test_replace_fails (void) {
    setup();
    replace_fails = true;
    restart();
    // Otherwise the menu would create a blank save, which then replaces the backup.
    TEST_CHECK(save_is(PATH_A, 1));
    TEST_CHECK(!load(PATH_A));
    TEST_CHECK(save_is(PATH_A, 1));
    TEST_CHECK(cart_is(2));
    replace_fails = false;
    TEST_CHECK(load(PATH_A));
    TEST_CHECK(save_is(PATH_A, 2));
    TEST_CHECK(save_is(PATH_A ".bak", 1));
    TEST_CHECK(cart_is(2));
}

TEST_LIST = {
    { "save is copied back at the next start", test_normal_cycle },
    { "unreadable state file blocks the next save", test_state_unreadable },
    { "state file cannot be cleared", test_state_clear_fails },
    { "state file cannot be set", test_state_set_fails },
    { "save path length limit", test_path_length },
    { "no state file path", test_state_path_missing },
    { "erased save memory is not copied back", test_blank_save },
    { "save file cannot be replaced", test_replace_fails },
    { NULL, NULL }
};
