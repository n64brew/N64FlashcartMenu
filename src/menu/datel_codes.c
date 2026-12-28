#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include "datel_codes.h"
#include <string.h>
#include <strings.h>
#include <rdk.h> // only included for debugf
#include <sys/stat.h>
#include <fatfs/ff.h>
#include "utils/fs.h"
#include "utils/utils.h"



#define MAX_FILE_SIZE KiB(128)

/** @brief Text file structure */
typedef struct {
    FILE *f; /**< File pointer */
    char *contents; /**< File contents */
    size_t length; /**< File length */
} cheat_file_t;

static cheat_file_t *cheat_file_text;

cheat_file_code_t cheat_codes[MAX_CHEAT_CODES]; // Global array to hold cheat codes

// Path of the ROM the in-memory cheat_codes array is currently considered current for
// (loaded from its cheat file, or applied/edited via the Datel Code Editor); NULL if none.
static path_t *cheats_synced_rom_path = NULL;
static char cheats_synced_game_code[4];
static uint8_t cheats_synced_version;
static int64_t cheats_synced_check_code;
static cheat_source_t cheat_source;

#define CHEAT_PACK_DIRECTORY "menu/cheats"

/**
 * @brief Generate a cheats array containing enabled cheats as address/value pairs.
 *        The last two entries will always be zero.
 * 
 * @param cheats_in Input array of type cheat_file_code_t.
 * @param cheats_out Output array (must be at least (MAX_CHEAT_CODES * 2 + 2) in size).
 * @return Number of address/value pairs written (including the trailing zeros).
 */
size_t generate_enabled_cheats_array(cheat_file_code_t *cheats_in, uint32_t *cheats_out) {
    size_t count = 0;
    for (int i = 0; i < MAX_CHEAT_CODES; ++i) {
        if (cheats_in[i].enabled && (cheats_in[i].address || cheats_in[i].value)) {
            cheats_out[count++] = cheats_in[i].address;
            cheats_out[count++] = (uint32_t)cheats_in[i].value;
        }
    }
    // Ensure the last two entries are zero
    cheats_out[count++] = 0;
    cheats_out[count++] = 0;

    return count;
}

/** * @brief Get the cheat codes.
 * 
 * @return Pointer to the array of cheat codes.
 */
cheat_file_code_t *get_cheat_codes(void) {
    return cheat_codes;
}

/** * @brief Set the cheat codes.
 * 
 * @param cheats Pointer to the array of cheat codes.
 */
void set_cheat_codes(cheat_file_code_t *cheats) {
    if (cheats) {
        memcpy(cheat_codes, cheats, sizeof(cheat_file_code_t) * MAX_CHEAT_CODES);
    } else {
        memset(cheat_codes, 0, sizeof(cheat_file_code_t) * MAX_CHEAT_CODES);
    }
}

/** * @brief Populate a cheat code with a description.
 * 
 * @param code Pointer to the cheat code structure.
 * @param description The description string to set.
 */
void populate_cheat_code_description(cheat_file_code_t *code, const char *description) {
    if (code && description) {
        strncpy(code->description, description, sizeof(code->description) - 1);
        code->description[sizeof(code->description) - 1] = '\0'; // Ensure null-termination
    }
}

/** * @brief Parse a cheat code string and populate the cheat code structure.
 * 
 * @param code Pointer to the cheat code structure to populate.
 * @param code_str The cheat code string in the format "address value description".
 */
void parse_cheat_code_string(cheat_file_code_t *code, const char *code_str) {
    if (code && code_str) {
        unsigned int addr = 0, val = 0;
        char description[32] = {0};
        int parsed = sscanf(code_str, " %x %x %31[^\n]", &addr, &val, description);
        if ((parsed == 2 || parsed == 3) && val > UINT16_MAX) {
            debugf("Failed to parse cheat code value above FFFF: %s\n", code_str);
            code->address = 0;
            code->value = 0;
            code->enabled = false;
            code->description[0] = '\0';
            return;
        }
        if (parsed == 3) {
            code->address = (uint32_t)addr;
            code->value   = (uint32_t)val;
            code->enabled = true;
            // CRLF input must not keep the line terminator in the description.
            size_t length = strlen(description);
            if (length && description[length - 1] == '\r') {
                description[length - 1] = '\0';
            }
            populate_cheat_code_description(code, description);
        } else if (parsed == 2) {
            code->address = (uint32_t)addr;
            code->value   = (uint32_t)val;
            code->enabled = true;
            code->description[0] = '\0';
        } else {
            debugf("Failed to parse cheat code string: %s\n", code_str);
            code->address = 0;
            code->value   = 0;
            code->enabled = false;
            code->description[0] = '\0'; // Clear description
        }
    } else {
        debugf("Invalid cheat code or code string provided.\n");
        if (code) {
            code->address = 0;
            code->value   = 0;
            code->enabled = false;
            code->description[0] = '\0'; // Clear description
        }
    }
}

/**
 * @brief Deinitialize the cheat file.
 */
static void deinit_cheat_file (void) {
    if (cheat_file_text) {
        if (cheat_file_text->f) {
            fclose(cheat_file_text->f);
        }
        if (cheat_file_text->contents) {
            free(cheat_file_text->contents);
        }
        free(cheat_file_text);
        cheat_file_text = NULL;
    }
}

cheat_file_load_err_t open_cheat_file(char *path) {
    if ((cheat_file_text = calloc(1, sizeof(cheat_file_t))) == NULL) {
        return CHEAT_FILE_LOAD_ERR_MEMORY_ALLOC_FAIL;
    }

    cheat_file_text->f = fopen(path, "r");

    if (cheat_file_text->f == NULL) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_OPEN_FAIL;
    }

    struct stat st;
    if (fstat(fileno(cheat_file_text->f), &st)) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_STAT_FAIL;
    }
    cheat_file_text->length = st.st_size;

    if (cheat_file_text->length <= 0) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_EMPTY;
    }

    if (cheat_file_text->length > MAX_FILE_SIZE) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_TOO_BIG;
    }

    if ((cheat_file_text->contents = malloc((cheat_file_text->length + 1) * sizeof(char))) == NULL) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_CONTENTS_ALLOC_FAIL;
    }

    if (fread(cheat_file_text->contents, cheat_file_text->length, 1, cheat_file_text->f) != 1) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_READ_FAIL;
    }
    // Tokenization uses C strings. Reject embedded NULs before parsing so a
    // valid prefix cannot hide malformed or uninspected data in the file.
    if (memchr(cheat_file_text->contents, '\0', cheat_file_text->length)) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_INVALID_CONTENTS;
    }
    cheat_file_text->contents[cheat_file_text->length] = '\0';

    int close_result = fclose(cheat_file_text->f);
    cheat_file_text->f = NULL;
    if (close_result) {
        deinit_cheat_file();
        return CHEAT_FILE_LOAD_ERR_FILE_CLOSE_FAIL;
    }
    return CHEAT_FILE_LOAD_OK;
}

void cheat_file_open_res_debug(cheat_file_load_err_t res) {
    switch (res) {
        case CHEAT_FILE_LOAD_OK:
            debugf("Cheat file loaded successfully.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_MEMORY_ALLOC_FAIL:
            debugf("Cheat file load error: Memory allocation failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_OPEN_FAIL:
            debugf("Cheat file load error: File open failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_STAT_FAIL:
            debugf("Cheat file load error: File stat failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_EMPTY:
            debugf("Cheat file load error: File is empty.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_TOO_BIG:
            debugf("Cheat file load error: File is too big.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_CONTENTS_ALLOC_FAIL:
            debugf("Cheat file load error: File contents allocation failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_READ_FAIL:
            debugf("Cheat file load error: File read failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_FILE_CLOSE_FAIL:
            debugf("Cheat file load error: File close failed.\n");
            break;
        case CHEAT_FILE_LOAD_ERR_INVALID_CONTENTS:
            debugf("Cheat file load error: Embedded NUL in file.\n");
            break;
        default:
            debugf("Cheat file load error: Unknown error.\n");
    }
}

bool load_cheats_from_file(char *path) {

    debugf("Cheat Editor: Loading cheats from path %s.\n", path);

    cheat_file_code_t previous_cheats[MAX_CHEAT_CODES];
    memcpy(previous_cheats, cheat_codes, sizeof(previous_cheats));

    cheat_file_load_err_t res_file_open = open_cheat_file(path);

    if (res_file_open == CHEAT_FILE_LOAD_OK) {
        debugf("Cheat Editor: Cheat file loaded successfully.\n");

        // Parse each line in the file as a cheat code string
        int code_count = 0;
        bool unsupported_line = false;
        char *line = cheat_file_text->contents;
        char *saveptr = NULL;
        char *token = strtok_r(line, "\n", &saveptr);

        while (token) {
            // Trim leading whitespace
            char *p = token;
            while (*p && isspace((unsigned char)*p)) p++;
            bool disabled = false;
            // ": " prefix means disabled code; still parse the code after the marker
            if (*p == ':') {
                disabled = true;
                p++;
                while (*p && isspace((unsigned char)*p)) p++;
            }
            // Skip empty or comment-only lines (#, ;, or //)
            if (*p && !(p[0] == '#' || p[0] == ';' || (p[0] == '/' && p[1] == '/'))) {
                if (code_count >= MAX_CHEAT_CODES) {
                    unsupported_line = true;
                } else {
                    parse_cheat_code_string(&cheat_codes[code_count], p);
                    bool parsed_ok = (cheat_codes[code_count].address != 0)
                                  || (cheat_codes[code_count].value   != 0);
                    if (parsed_ok) {
                        if (disabled)
                            cheat_codes[code_count].enabled = false;
                        code_count++;
                    } else {
                        unsupported_line = true;
                    }
                }
            }
            token = strtok_r(NULL, "\n", &saveptr);
        }

        // Zero out any remaining cheat codes
        for (int i = code_count; i < MAX_CHEAT_CODES; ++i) {
            memset(&cheat_codes[i], 0, sizeof(cheat_file_code_t));
        }

        if (unsupported_line) {
            set_cheat_codes(previous_cheats);
            deinit_cheat_file();
            debugf("Cheat Editor: Cheat file contains unsupported syntax.\n");
            return false;
        }

        set_cheat_codes(cheat_codes);

        deinit_cheat_file();

        #if DEBUG
        // --DEBUG CODE
        uint32_t cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
        size_t cheat_item_count = generate_enabled_cheats_array(get_cheat_codes(), cheats);
        debugf("Cheat Editor: Parsed and generated %u cheat items from file.\n", cheat_item_count);
        // --END DEBUG CODE
        #endif

        return true;
    }
    else if (res_file_open == CHEAT_FILE_LOAD_ERR_FILE_EMPTY) {
        set_cheat_codes(NULL);
        deinit_cheat_file();
        debugf("Cheat Editor: Cheat file is empty; loaded as an empty list.\n");
        return true;
    }
    else {
        cheat_file_open_res_debug(res_file_open);
        set_cheat_codes(previous_cheats);
        deinit_cheat_file();
        return false;
    }
}

/* A header check code identifies the ROM revision independently of its filename.
 * Only safe ASCII IDs are accepted; do not use regionless or title-only matches. */
static path_t *shared_cheat_path(const char *storage_prefix, const rom_info_t *rom_info) {
    uint64_t check_code = (uint64_t)rom_info->check_code;
    if (!check_code || check_code == UINT64_MAX) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(rom_info->game_code); ++i) {
        char c = rom_info->game_code[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            return NULL;
        }
    }
    char filename[32];
    int length = snprintf(filename, sizeof(filename), "%.4s-%02X-%016llX.datel",
        rom_info->game_code, (unsigned int)rom_info->version, (unsigned long long)check_code);
    if (length < 0 || (size_t)length >= sizeof(filename)) {
        return NULL;
    }
    path_t *path = path_init(storage_prefix, CHEAT_PACK_DIRECTORY);
    path_push(path, filename);
    return path;
}

/* Distinguish missing files from a failed lookup. An existing but unreadable
 * local override must never silently fall back to a different cheat list. */
typedef enum {
    CHEAT_PATH_MISSING,
    CHEAT_PATH_FOUND,
    CHEAT_PATH_ERROR,
    CHEAT_PATH_RECOVERY,
} cheat_path_status_t;

/* FatFs limits the final component in UTF-16 code units, not UTF-8 bytes.
 * Paths from the FAT directory API have valid UTF-8 names. */
static const char *cheat_filename(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool cheat_filename_fits(const char *path, size_t suffix_length) {
    size_t units = suffix_length;
    for (const unsigned char *p = (const unsigned char *)cheat_filename(path); *p; ++p) {
        if ((*p & 0xC0) != 0x80) {
            units += *p >= 0xF0 ? 2 : 1;
        }
    }
    return units <= FF_MAX_LFN;
}

/* Append .bak/.tmp where possible. At the FatFs limit, replace .datel
 * with .d.bak/.d.tmp or .cht with .cbk/.ctm. Keep the complete stem and
 * use distinct sidecars for each supported cheat file extension. */
static char *cheat_sidecar_path(const char *path, const char *suffix) {
    if (!cheat_filename_fits(path, 0)) {
        return NULL;
    }
    size_t prefix_length = strlen(path);
    if (!cheat_filename_fits(path, strlen(suffix))) {
        const char *extension = strrchr(cheat_filename(path), '.');
        if (!extension) {
            return NULL;
        }
        if (strcasecmp(extension, ".datel") == 0) {
            prefix_length = (size_t)(extension - path) + 2; // retain ".d"
        } else if (strcasecmp(extension, ".cht") == 0) {
            prefix_length = (size_t)(extension - path);
            if (strcmp(suffix, ".bak") == 0) {
                suffix = ".cbk";
            } else if (strcmp(suffix, ".tmp") == 0) {
                suffix = ".ctm";
            } else {
                return NULL;
            }
        } else {
            return NULL;
        }
    }
    size_t suffix_length = strlen(suffix);
    char *sidecar = malloc(prefix_length + suffix_length + 1);
    if (sidecar) {
        memcpy(sidecar, path, prefix_length);
        memcpy(sidecar + prefix_length, suffix, suffix_length + 1);
    }
    return sidecar;
}

static cheat_path_status_t cheat_path_status(path_t *path) {
    if (!cheat_filename_fits(path_get(path), 0)) {
        return CHEAT_PATH_MISSING;
    }
    struct stat st;
    if (stat(path_get(path), &st) == 0) {
        return S_ISREG(st.st_mode) ? CHEAT_PATH_FOUND : CHEAT_PATH_ERROR;
    }
    if (errno != ENOENT) {
        return CHEAT_PATH_ERROR;
    }
    // A missing destination may be the result of an interrupted replacement.
    // Never silently choose another list while its previous contents are recoverable.
    char *backup = cheat_sidecar_path(path_get(path), ".bak");
    if (!backup) {
        return CHEAT_PATH_ERROR;
    }
    cheat_path_status_t status;
    if (stat(backup, &st) == 0) {
        debugf("Cheats: Restore or inspect backup %s before loading\n", backup);
        status = CHEAT_PATH_RECOVERY;
    } else {
        status = errno == ENOENT ? CHEAT_PATH_MISSING : CHEAT_PATH_ERROR;
    }
    free(backup);
    return status;
}

bool load_cheats_for_rom_path(path_t *rom_path, const char *storage_prefix, const rom_info_t *rom_info) {
    invalidate_cheats_sync();
    set_cheat_codes(NULL);
    if (!rom_path || !storage_prefix || !rom_info) {
        cheat_source = CHEAT_SOURCE_ERROR;
        return false;
    }

    path_t *cheat_path = path_clone(rom_path);
    path_ext_replace(cheat_path, "datel");
    cheat_path_status_t status = cheat_path_status(cheat_path);
    cheat_source_t source = CHEAT_SOURCE_LOCAL;

    if (status == CHEAT_PATH_MISSING) {
        path_free(cheat_path);
        cheat_path = shared_cheat_path(storage_prefix, rom_info);
        source = CHEAT_SOURCE_SHARED;
        status = cheat_path ? cheat_path_status(cheat_path) : CHEAT_PATH_MISSING;
    }

    bool loaded = false;
    if (status == CHEAT_PATH_FOUND) {
        debugf("Cheats: Loading cheats from %s.\n", path_get(cheat_path));
        loaded = load_cheats_from_file(path_get(cheat_path));
        cheat_source = loaded ? source : CHEAT_SOURCE_ERROR;
    } else if (status == CHEAT_PATH_MISSING) {
        debugf("Cheats: No cheat file found, clearing cheat list.\n");
        loaded = true;
        cheat_source = CHEAT_SOURCE_NONE;
    } else {
        cheat_source = status == CHEAT_PATH_RECOVERY ? CHEAT_SOURCE_RECOVERY : CHEAT_SOURCE_ERROR;
        debugf("Cheats: Failed to check cheat file path.\n");
    }
    path_free(cheat_path);

    // Cache only a successful load or confirmed absence, never a lookup/read error.
    // Retain path-based editor state, but invalidate if the header changes at that path.
    if (loaded) {
        cheats_synced_rom_path = path_clone(rom_path);
        memcpy(cheats_synced_game_code, rom_info->game_code, sizeof(cheats_synced_game_code));
        cheats_synced_version = rom_info->version;
        cheats_synced_check_code = rom_info->check_code;
    }
    return loaded;
}

bool cheats_loaded_for_rom_path(path_t *rom_path, const rom_info_t *rom_info) {
    return rom_path && rom_info && cheats_synced_rom_path &&
        path_are_match(cheats_synced_rom_path, rom_path) &&
        !memcmp(cheats_synced_game_code, rom_info->game_code, sizeof(cheats_synced_game_code)) &&
        cheats_synced_version == rom_info->version && cheats_synced_check_code == rom_info->check_code;
}

void invalidate_cheats_sync(void) {
    path_free(cheats_synced_rom_path);
    cheats_synced_rom_path = NULL;
    cheat_source = CHEAT_SOURCE_NONE;
}

cheat_summary_t cheats_get_summary(void) {
    cheat_summary_t summary = {.source = cheat_source};
    for (int i = 0; i < MAX_CHEAT_CODES; ++i) {
        if (cheat_codes[i].address || cheat_codes[i].value) {
            summary.available++;
            if (cheat_codes[i].enabled) {
                summary.enabled++;
            }
        }
    }
    return summary;
}

const char *cheats_source_name(cheat_source_t source) {
    switch (source) {
        case CHEAT_SOURCE_LOCAL: return "Local override";
        case CHEAT_SOURCE_SHARED: return "Shared pack";
        case CHEAT_SOURCE_ERROR: return "Load error";
        case CHEAT_SOURCE_RECOVERY: return "Recover .bak";
        default: return "No file";
    }
}

bool cheats_allowed_for_boot(bool confirmed) {
    return cheat_source != CHEAT_SOURCE_SHARED || confirmed;
}

static bool write_cheats(FILE *f) {
    bool ok = true;
    for (int i = 0; i < MAX_CHEAT_CODES && ok; ++i) {
        const cheat_file_code_t *code = &cheat_codes[i];
        if (code->address != 0 || code->value != 0) {
            if (!code->enabled && fputs(": ", f) == EOF) {
                ok = false;
                break;
            }
            if (code->description[0]) {
                ok = fprintf(f, "%08lX %04X %s\n", (unsigned long)code->address,
                    (unsigned int)code->value, code->description) >= 0;
            } else {
                ok = fprintf(f, "%08lX %04X\n", (unsigned long)code->address,
                    (unsigned int)code->value) >= 0;
            }
        }
    }
    if (fflush(f) != 0 || ferror(f)) {
        ok = false;
    }
    return fclose(f) == 0 && ok;
}

/* O_EXCL is mapped to FA_CREATE_NEW by the RDK FAT backend. No check-then-
 * truncate fallback: an existing file must remain untouched. */
static bool create_cheats_file(char *path) {
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) {
        return false;
    }
    FILE *file = fdopen(fd, "w");
    if (!file) {
        close(fd);
        unlink(path);
        return false;
    }
    if (!write_cheats(file)) {
        unlink(path);
        return false;
    }
    return true;
}

/* FatFs does not support replacing an existing destination with f_rename.
 * Stage the complete file first, keep the previous file as a backup until the
 * staged file is committed, and restore it if the commit fails. Never remove
 * a backup that may be needed for recovery after an interrupted save. */
static bool save_cheats_file(char *path, bool create_only) {
    struct stat st;
    bool had_previous = stat(path, &st) == 0;
    if (had_previous ? (create_only || !S_ISREG(st.st_mode)) : errno != ENOENT) {
        return false;
    }

    char *temporary = cheat_sidecar_path(path, ".tmp");
    char *backup = cheat_sidecar_path(path, ".bak");
    if (!temporary || !backup) {
        free(temporary);
        free(backup);
        return false;
    }
    bool ok = false;
    // Refuse to overwrite recovery files or a temporary file from an earlier save.
    if (stat(backup, &st) == 0 || errno != ENOENT ||
        !create_cheats_file(temporary)) {
        goto done;
    }

    if (had_previous &&
        f_rename(strip_fs_prefix(path), strip_fs_prefix(backup)) != FR_OK) {
        goto discard_temporary;
    }

    if (f_rename(strip_fs_prefix(temporary), strip_fs_prefix(path)) == FR_OK) {
        ok = true;
        if (had_previous && unlink(backup) != 0) {
            debugf("Cheats: Could not remove backup %s after save\n", backup);
        }
    } else if (had_previous &&
        f_rename(strip_fs_prefix(backup), strip_fs_prefix(path)) != FR_OK) {
        // The original contents remain in the backup for manual recovery.
        debugf("Cheats: Could not restore %s; original retained at %s\n", path, backup);
    }

discard_temporary:
    if (!ok) {
        unlink(temporary);
    }
done:
    free(temporary);
    free(backup);
    return ok;
}

bool save_cheats_to_file(char *path) {
    return save_cheats_file(path, false);
}

bool save_cheats_local(path_t *rom_path, bool create_only) {
    if (!rom_path) {
        return false;
    }
    path_t *path = path_clone(rom_path);
    path_ext_replace(path, "datel");
    bool saved = save_cheats_file(path_get(path), create_only);
    path_free(path);
    if (saved) {
        cheat_source = CHEAT_SOURCE_LOCAL;
    }
    return saved;
}

static bool ensure_directory(path_t *path) {
    struct stat st;
    if (mkdir(path_get(path), 0777) == 0) {
        return true;
    }
    return errno == EEXIST && stat(path_get(path), &st) == 0 && S_ISDIR(st.st_mode);
}

bool export_cheats_to_pack(const char *storage_prefix, const rom_info_t *rom_info) {
    if (!storage_prefix || !rom_info) {
        return false;
    }
    path_t *file = shared_cheat_path(storage_prefix, rom_info);
    if (!file) {
        return false;
    }
    path_t *directory = path_init(storage_prefix, "menu");
    bool ok = ensure_directory(directory);
    path_push(directory, "cheats");
    ok = ok && ensure_directory(directory) && save_cheats_file(path_get(file), true);
    path_free(directory);
    path_free(file);
    // Exporting creates a new pack, but does not change the current source.
    return ok;
}
