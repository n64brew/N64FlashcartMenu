#include <errno.h>
#include <miniz.h>
#include <miniz_zip.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../cart_load.h"
#include "../labels_db.h"
#include "../fonts.h"
#include "../png_decoder.h"
#include "../ui_components/constants.h"
#include "../ui_components.h"
#include "../zip_entry_count.h"
#include "utils/fs.h"
#include "views.h"
#include "../sound.h"

static const char *archive_extensions[] = { "zip", NULL };
static const char *cheat_extensions[] = {"cht", "datel", NULL};
static const char *disk_extensions[] = { "ndd", NULL };
static const char *emulator_extensions[] = { "nes", "fc", "sfc", "smc", "fig", "swc", "gb", "gbc", "sms", "gg", "sg", "chf", "rzx", "mx1", "mx2", "emu", NULL };
static const char *image_extensions[] = { "png", NULL };
static const char *music_extensions[] = { "mp3", NULL };
static const char *video_extensions[] = { "m1v", "mpg", "mpeg", "dat", "dv64", "h264", "264", "avc", NULL };
static const char *n64_rom_extensions[] = { "z64", "n64", "v64", "rom", NULL };
static const char *patch_extensions[] = { "bps", "ips", "aps", "ups", "xdelta", "vcdiff", NULL };
static const char *save_extensions[] = { "sav", "eep", "sra", "srm", "fla", NULL };
static const char *text_extensions[] = { "txt", "ini", "yml", "yaml", NULL };

#define ARCHIVE_MAX_ENTRIES_JUMPER_PAK 512
// 固定上限，扫描大型目录时也能控制 Jumper Pak（4 MiB）系统的内存占用。
#define DIRECTORY_MAX_ENTRIES_JUMPER_PAK 1024

static bool archive_entry_limit_exceeded = false;
static bool archive_entry_precheck_failed = false;
static bool directory_entry_limit_exceeded = false;

// SC64SS：选中图片后稍作停留，再于后台解码并显示在文件列表旁边；列表会相应变窄，
// 因此浏览截图文件夹时不必逐张打开图片。
#define PREVIEW_W       256
#define PREVIEW_H       192
#define PREVIEW_X1      (LIST_SCROLLBAR_X - 8)
#define PREVIEW_X0      (PREVIEW_X1 - PREVIEW_W)
#define PREVIEW_Y0      ((VISIBLE_AREA_Y0 + TAB_HEIGHT + LAYOUT_ACTIONS_SEPARATOR_Y) / 2 - PREVIEW_H / 2)
#define PREVIEW_Y1      (PREVIEW_Y0 + PREVIEW_H)
#define PREVIEW_LIST_W  (PREVIEW_X0 - 8 - VISIBLE_AREA_X0)
#define BOXART_PREVIEW_TIME 350

#define PREVIEW_CACHE   6                 // 保留最近解码的 6 张图片，滚回时可即时显示

static surface_t *preview_image = NULL;   // 当前显示的图片：缓存中的表面，或 NULL
static int preview_shown = -1;            // 当前显示图片对应的目录项
static int preview_index = -1;            // 正在解码的目录项（-1 表示无）
static bool preview_loading = false;
static bool preview_slot = false;         // 当前选中图片时，列表为预览区域让出空间
static int preview_rest_index = -1;       // 光标当前停留的目录项
static int preview_rest = 0;              // 光标在该目录项停留的帧数
static int preview_failed = -1;           // 解码失败的目录项，不再重复尝试
static struct { int index; surface_t *img; } preview_cache[PREVIEW_CACHE];
static int preview_cache_next = 0;        // 下次解码要替换的缓存槽（最旧的一项）
static component_boxart_t *browser_boxart = NULL;
static int browser_boxart_index = -1;
static surface_t *browser_label_thumbnail = NULL;
static int browser_label_index = -1;
static int browser_boxart_rest_index = -1;
static int browser_boxart_rest = 0;

static void browser_boxart_free(void) {
    if (!browser_boxart) {
        browser_boxart_index = -1;
        return;
    }
    component_boxart_t *boxart = browser_boxart;
    browser_boxart = NULL;
    browser_boxart_index = -1;
    if (boxart->image) {
        rspq_wait();
    }
    ui_components_boxart_free(boxart);
}

static void browser_label_free(void) {
    if (browser_label_thumbnail) {
        rspq_wait();
        surface_free(browser_label_thumbnail);
        free(browser_label_thumbnail);
        browser_label_thumbnail = NULL;
    }
    browser_label_index = -1;
}

static surface_t *browser_label_from_rom(menu_t *menu, entry_t *entry) {
    if (!entry || !entry->name || !labels_db_available()) return NULL;

    path_t *rom_path = path_clone_push(menu->browser.directory, entry->name);
    if (!rom_path) return NULL;
    uint32_t id;
    bool has_id = labels_db_rom_id(path_get(rom_path), &id);
    path_free(rom_path);
    if (!has_id) return NULL;

    surface_t *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    if (!labels_db_load(id, image)) {
        free(image);
        return NULL;
    }
    return image;
}

static void browser_preview_from_fallbacks(menu_t *menu, entry_t *entry,
                                           int selected_index) {
    browser_label_thumbnail = browser_label_from_rom(menu, entry);
    browser_label_index = selected_index;
}

static void boxart_decoder_callback(png_err_t err, surface_t *decoded_image, void *callback_data) {
    component_boxart_t *boxart = (component_boxart_t *)callback_data;
    if (browser_boxart != boxart) {
        if (decoded_image) {
            surface_free(decoded_image);
            free(decoded_image);
        }
        return;
    }

    if (err == PNG_OK && decoded_image) {
        boxart->image = decoded_image;
        boxart->state = BOXART_STATE_COMPLETED;
    } else {
        if (decoded_image) {
            surface_free(decoded_image);
            free(decoded_image);
        }
        boxart->image = NULL;
        boxart->state = (err == PNG_ERR_ABORTED) ? BOXART_STATE_ABORTED : BOXART_STATE_FAILED;
    }
}

static component_boxart_t *ui_components_boxart_init_from_rom_path(char *image_path) {
    component_boxart_t *boxart = calloc(1, sizeof(*boxart));
    if (!boxart) {
        return NULL;
    }
    boxart->state = BOXART_STATE_LOADING;
    png_err_t err = png_decoder_start(
        image_path, BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
        boxart_decoder_callback, boxart);
    if (err != PNG_OK) {
        boxart->state = BOXART_STATE_FAILED;
    }
    return boxart;
}

static component_boxart_t *browser_preview_from_boxart(menu_t *menu, entry_t *entry) {
    if (!entry || !entry->name) {
        return NULL;
    }

    char boxart_path[1024] = {0};
    const char *dir = path_get(menu->browser.directory);
    const char *name = entry->name;
    size_t dir_len = strlen(dir);
    const char *dot = strrchr(name, '.');
    size_t base_name_len = dot ? (size_t)(dot - name) : strlen(name);
    size_t total_len = dir_len + 8 + base_name_len + 4 + 1;
    if (total_len >= sizeof(boxart_path)) {
        return NULL;
    }

    char *ptr = boxart_path;
    memcpy(ptr, dir, dir_len); ptr += dir_len;
    memcpy(ptr, "/boxart/", 8); ptr += 8;
    memcpy(ptr, name, base_name_len); ptr += base_name_len;
    memcpy(ptr, ".png", 4); ptr += 4;
    *ptr = '\0';

    component_boxart_t *boxart = ui_components_boxart_init_from_rom_path(boxart_path);
    if (boxart && boxart->state == BOXART_STATE_FAILED) {
        ui_components_boxart_free(boxart);
        return NULL;
    }
    return boxart;
}

static void preview_abort (void) {
    if (preview_loading) {
        png_decoder_abort();
        preview_loading = false;
    }
    preview_index = -1;
}

// 目录项发生变化或离开浏览器时清空预览；图片查看器随后会使用解码器和相关内存。
static void preview_drop (void) {
    preview_abort();
    browser_boxart_free();
    browser_label_free();
    browser_boxart_rest_index = -1;
    browser_boxart_rest = 0;
    bool has_images = false;
    for (int i = 0; i < PREVIEW_CACHE; i++) {
        has_images |= preview_cache[i].img != NULL;
    }
    if (has_images) {
        rspq_wait();
    }
    for (int i = 0; i < PREVIEW_CACHE; i++) {
        if (preview_cache[i].img) {
            surface_free(preview_cache[i].img);
            free(preview_cache[i].img);
            preview_cache[i].img = NULL;
        }
        preview_cache[i].index = -1;
    }
    preview_cache_next = 0;
    preview_image = NULL;
    preview_shown = -1;
    preview_failed = -1;
}

static surface_t *preview_cached (int index) {
    for (int i = 0; i < PREVIEW_CACHE; i++) {
        if (preview_cache[i].img && (preview_cache[i].index == index)) {
            return preview_cache[i].img;
        }
    }
    return NULL;
}

static void preview_callback (png_err_t err, surface_t *decoded_image, void *callback_data) {
    (void) callback_data;
    preview_loading = false;
    if ((err != PNG_OK) || !decoded_image) {   // 当前目录项没有预览图，清除之前显示的其他图片
        preview_failed = preview_index;
        preview_index = -1;
        preview_image = NULL;
        preview_shown = -1;
        return;
    }
    int k = preview_cache_next;
    preview_cache_next = (preview_cache_next + 1) % PREVIEW_CACHE;
    if (preview_cache[k].img) {
        rspq_wait();
        surface_free(preview_cache[k].img);
        free(preview_cache[k].img);
    }
    preview_cache[k].index = preview_index;
    preview_cache[k].img = decoded_image;
    preview_image = decoded_image;
    preview_shown = preview_index;
    preview_index = -1;
}

static void preview_follow (menu_t *menu) {
    entry_t *e = menu->browser.entry;
    bool want_image = menu->settings.preview_enabled &&
        menu->browser.valid && !menu->browser.archive && e &&
        (e->type == ENTRY_TYPE_IMAGE);
    bool want_boxart = menu->settings.preview_enabled &&
        menu->browser.valid && !menu->browser.archive && e &&
        (e->type == ENTRY_TYPE_ROM);
    preview_slot = want_image;

    if (want_image) {
        browser_boxart_free();
        browser_label_free();
    } else {
        preview_abort();
        preview_image = NULL;
        preview_shown = -1;
        preview_rest = 0;
        if (!want_boxart) {
            browser_boxart_free();
            browser_label_free();
            browser_boxart_rest_index = -1;
            browser_boxart_rest = 0;
            return;
        }
    }

    int want = menu->browser.selected;
    if (want_boxart) {
        if (browser_boxart_index == want) {
            if (browser_boxart && browser_boxart->state == BOXART_STATE_FAILED) {
                browser_boxart_free();
                browser_label_free();
                browser_boxart_index = want;
                // 本地 boxart PNG 解码失败后回退到 labels.db。
                browser_preview_from_fallbacks(menu, e, want);
                return;
            } else {
                return;
            }
        }
        if (browser_label_index == want) return;
        browser_boxart_free();
        browser_label_free();
        if (browser_boxart_rest_index != want) {
            browser_boxart_rest_index = want;
            browser_boxart_rest = 0;
        }
        if (++browser_boxart_rest < 3) {
            return;
        }
        // 优先本地 boxart；无封面时再回退到 labels.db。
        browser_boxart = browser_preview_from_boxart(menu, e);
        if (browser_boxart && browser_boxart->state != BOXART_STATE_FAILED) {
            browser_boxart_index = want;
            return;
        }
        browser_boxart_free();
        browser_boxart_index = want;
        browser_preview_from_fallbacks(menu, e, want);
        return;
    }

    if (preview_shown == want) {
        if (preview_loading && (preview_index != want)) {
            preview_abort();            // 取消光标已离开的目录项的解码
        }
        return;
    }
    surface_t *cached = preview_cached(want);
    if (cached) {
        preview_abort();
        preview_image = cached;
        preview_shown = want;
        return;
    }
    if (preview_loading && (preview_index == want)) {
        return;                         // 解码进行中，暂时保留上一张缩略图
    }
    if (want == preview_failed) {
        preview_image = NULL;
        preview_shown = -1;
        return;
    }
    if (preview_rest_index != want) {
        preview_rest_index = want;
        preview_rest = 0;
    }
    if (++preview_rest < 3) {
            return;                         // 光标需短暂停留，快速滚动时不启动解码
    }
    preview_abort();                    // 取消其他正在进行的解码
    path_t *path = path_clone_push(menu->browser.directory, e->name);
    preview_index = want;
    preview_loading = true;
    if (png_decoder_start(path_get(path), PREVIEW_W, PREVIEW_H, preview_callback, menu) != PNG_OK) {
        preview_loading = false;        // 解码器忙或内存不足：本次不显示该项预览
        preview_index = -1;
    }
    path_free(path);
}

static void preview_draw (void) {
    if (!preview_slot) {
        return;
    }
    ui_components_box_draw(PREVIEW_X0 - 2, PREVIEW_Y0 - 2, PREVIEW_X1 + 2, PREVIEW_Y1 + 2, RGBA32(0x00, 0x00, 0x00, 0xC0));
    ui_components_border_draw(PREVIEW_X0 - 2, PREVIEW_Y0 - 2, PREVIEW_X1 + 2, PREVIEW_Y1 + 2);
    if (preview_image) {
        int x = PREVIEW_X0 + (PREVIEW_W - preview_image->width) / 2;
        int y = PREVIEW_Y0 + (PREVIEW_H - preview_image->height) / 2;
        rdpq_set_mode_copy(false);
        rdpq_tex_blit(preview_image, x, y, NULL);
    }
}

static const char *hidden_root_paths[] = {
    "/menu.bin",
    "/menu",
    "/N64FlashcartMenu.n64",
    "/ED64",
    "/ED64P",
    "/sc64menu.n64",
    // Windows 系统垃圾文件
    "/System Volume Information",
    // macOS 系统垃圾文件
    "/.fseventsd",
    "/.Spotlight-V100",
    "/.Trashes",
    "/.VolumeIcon.icns",
    "/.metadata_never_index",
    NULL,
};

struct substr { const char *str; size_t len; };
#define substr(str) ((struct substr){ str, sizeof(str) - 1 })

static const struct substr hidden_basenames[] = {
    substr("desktop.ini"), // Windows 资源管理器设置
    substr("Thumbs.db"),   // Windows 资源管理器缩略图
    substr(".DS_Store"),   // macOS Finder 设置
};
#define HIDDEN_BASENAMES_COUNT (sizeof(hidden_basenames) / sizeof(hidden_basenames[0]))

static const struct substr hidden_prefixes[] = {
    substr("._"), // macOS “AppleDouble” 元数据文件
};
#define HIDDEN_PREFIXES_COUNT (sizeof(hidden_prefixes) / sizeof(hidden_prefixes[0]))

// static bool file_is_fat_hidden (const char *full_path) { // 检查 FAT 隐藏属性
//     struct stat st;
    
//     if (stat(full_path, &st) == 0) {
//         return FAT_ATTR_IS_HID(&st);
//     }
    
//     return false;
// }

static bool path_is_hidden (path_t *path) {
    char *stripped_path = strip_fs_prefix(path_get(path));

    // 根据完整路径检查隐藏文件
    for (size_t i = 0; hidden_root_paths[i] != NULL; i++) {
        if (strcmp(stripped_path, hidden_root_paths[i]) == 0) {
            return true;
        }
    }

    char *basename = file_basename(stripped_path);
    size_t basename_len = strlen(basename);

    // 根据文件名检查隐藏文件
    for (size_t i = 0; i < HIDDEN_BASENAMES_COUNT; i++) {
        if (basename_len == hidden_basenames[i].len &&
            strncmp(basename, hidden_basenames[i].str, hidden_basenames[i].len) == 0) {
            return true;
        }
    }
    
    // 根据文件名前缀检查隐藏文件
    for (size_t i = 0; i < HIDDEN_PREFIXES_COUNT; i++) {
        if (basename_len > hidden_prefixes[i].len &&
            strncmp(basename, hidden_prefixes[i].str, hidden_prefixes[i].len) == 0) {
            return true;
        }
    }

    // if (file_is_fat_hidden(path_get(path))) { // 检查 FAT 隐藏属性
    //     return true;                         // 是隐藏文件
    // }

    return false;
}

static int compare_entry (const void *pa, const void *pb) {
    entry_t *a = (entry_t *) (pa);
    entry_t *b = (entry_t *) (pb);

    if (a->type != b->type) {
        if (a->type == ENTRY_TYPE_DIR) {
            return -1;
        } else if (b->type == ENTRY_TYPE_DIR) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ARCHIVE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ARCHIVE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_DISK) {
            return -1;
        } else if (b->type == ENTRY_TYPE_DISK) {
            return 1;
        } else if (a->type == ENTRY_TYPE_EMULATOR) {
            return -1;
        } else if (b->type == ENTRY_TYPE_EMULATOR) {
            return 1;
        } else if (a->type == ENTRY_TYPE_IMAGE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_IMAGE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_MUSIC) {
            return -1;
        } else if (b->type == ENTRY_TYPE_MUSIC) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM_CHEAT) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_CHEAT) {
            return 1;
        } else if (a->type == ENTRY_TYPE_ROM_PATCH) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_PATCH) {
            return 1;
        } else if (a->type == ENTRY_TYPE_SAVE) {
            return -1;
        } else if (b->type == ENTRY_TYPE_SAVE) {
            return 1;
        } else if (a->type == ENTRY_TYPE_TEXT) {
            return -1;
        } else if (b->type == ENTRY_TYPE_TEXT) {
            return 1;
        }
    }

    return strcasecmp((const char *) (a->name), (const char *) (b->name));
}

static void browser_list_free (menu_t *menu) {
    if (menu->browser.archive) {
        mz_zip_reader_end(&menu->browser.zip);
    }
    menu->browser.archive = false;

    for (int i = menu->browser.entries - 1; i >= 0; i--) {
        free(menu->browser.list[i].name);
    }

    free(menu->browser.list);

    menu->browser.list = NULL;
    menu->browser.list_capacity = 0;
    menu->browser.entries = 0;
    menu->browser.entry = NULL;
    menu->browser.selected = -1;
}

static bool browser_list_reserve(menu_t *menu, int32_t required) {
    if (required <= menu->browser.list_capacity) {
        return false;
    }

    int32_t new_capacity = menu->browser.list_capacity > 0 ? menu->browser.list_capacity : 32;
    while (new_capacity < required) {
        int32_t growth = new_capacity / 2;
        if (growth <= 0 || new_capacity > INT32_MAX - growth) {
            return true;
        }
        new_capacity += growth;
    }

    entry_t *grown = realloc(menu->browser.list, new_capacity * sizeof(entry_t));
    if (!grown) {
        return true;
    }

    menu->browser.list = grown;
    menu->browser.list_capacity = new_capacity;
    return false;
}

static bool load_archive (menu_t *menu) {
    browser_list_free(menu);
    archive_entry_limit_exceeded = false;
    archive_entry_precheck_failed = false;

    uint64_t prechecked_entries = 0;
    if (!zip_try_read_entry_count(path_get(menu->browser.directory), &prechecked_entries)) {
        archive_entry_precheck_failed = true;
        return true;
    }

    if (!is_memory_expanded() && prechecked_entries > ARCHIVE_MAX_ENTRIES_JUMPER_PAK) {
        archive_entry_limit_exceeded = true;
        return true;
    }

    mz_zip_zero_struct(&menu->browser.zip);
    if (!mz_zip_reader_init_file(&menu->browser.zip, path_get(menu->browser.directory), 0)) {
        return true;
    }

    menu->browser.archive = true;
    int32_t zip_entries = (int32_t)mz_zip_reader_get_num_files(&menu->browser.zip);

    if (!is_memory_expanded() && zip_entries > ARCHIVE_MAX_ENTRIES_JUMPER_PAK) {
        archive_entry_limit_exceeded = true;
        browser_list_free(menu);
        return true;
    }

    menu->browser.entries = 0;

    for (int32_t i = 0; i < zip_entries; i++) {
        if (browser_list_reserve(menu, menu->browser.entries + 1)) {
            browser_list_free(menu);
            return true;
        }

        entry_t *entry = &menu->browser.list[menu->browser.entries];

        mz_zip_archive_file_stat info;
        if (!mz_zip_reader_file_stat(&menu->browser.zip, i, &info)) {
            browser_list_free(menu);
            return true;
        }

        entry->name = strdup(info.m_filename);
        if (!entry->name) {
            browser_list_free(menu);
            return true;
        }

        entry->type = ENTRY_TYPE_ARCHIVED;
        entry->size = info.m_uncomp_size;
        entry->index = i;
        menu->browser.entries++;
    }

    if (menu->browser.entries > 0) {
        menu->browser.selected = 0;
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    qsort(menu->browser.list, menu->browser.entries, sizeof(entry_t), compare_entry);

    return false;
}

static bool load_directory (menu_t *menu) {
    int result;
    dir_t info;

    preview_drop();                     // SC64SS：目录项将被替换
    browser_list_free(menu);
    directory_entry_limit_exceeded = false;

    path_t *path = path_clone(menu->browser.directory);

    result = dir_findfirst(path_get(path), &info);

    while (result == 0) {
        bool hide = false;
        const char *ext = NULL;

        if (!menu->settings.show_protected_entries) {
            path_push(path, info.d_name);
            hide = path_is_hidden(path);
            path_pop(path);
        }

        if (info.d_type != DT_DIR) {
            ext = file_get_extension(info.d_name);
        }

        if (!menu->settings.show_saves_folder) {
            if (strcmp(info.d_name, SAVE_DIRECTORY_NAME) == 0) {
                hide = true;
            }
        }

        if (!hide && !menu->settings.show_save_files) {
            if (ext && file_has_extensions_ex(ext, save_extensions)) {
                hide = true;
            }
        }

        if (!hide && !menu->settings.show_cheat_files) {
            if (ext && file_has_extensions_ex(ext, cheat_extensions)) {
                hide = true;
            }
        }

        if (!hide) {
            if (!is_memory_expanded() && menu->browser.entries >= DIRECTORY_MAX_ENTRIES_JUMPER_PAK) {
                path_free(path);
                browser_list_free(menu);
                directory_entry_limit_exceeded = true;
                return true;
            }

            if (browser_list_reserve(menu, menu->browser.entries + 1)) {
                path_free(path);
                browser_list_free(menu);
                return true;
            }

            entry_t *entry = &menu->browser.list[menu->browser.entries];

            entry->name = strdup(info.d_name);
            if (!entry->name) {
                path_free(path);
                browser_list_free(menu);
                return true;
            }

            if (info.d_type == DT_DIR) {
                entry->type = ENTRY_TYPE_DIR;
            } else if (ext && file_has_extensions_ex(ext, n64_rom_extensions)) {
                entry->type = ENTRY_TYPE_ROM;
            } else if (ext && file_has_extensions_ex(ext, disk_extensions)) {
                entry->type = ENTRY_TYPE_DISK;
            } else if (ext && file_has_extensions_ex(ext, patch_extensions)) {
                entry->type = ENTRY_TYPE_ROM_PATCH;
            } else if (ext && file_has_extensions_ex(ext, cheat_extensions)) {
                entry->type = ENTRY_TYPE_ROM_CHEAT;
            } else if (ext && file_has_extensions_ex(ext, emulator_extensions)) {
                entry->type = ENTRY_TYPE_EMULATOR;
            } else if (ext && file_has_extensions_ex(ext, save_extensions)) {
                entry->type = ENTRY_TYPE_SAVE;
            } else if (ext && file_has_extensions_ex(ext, image_extensions)) {
                entry->type = ENTRY_TYPE_IMAGE;
            } else if (ext && file_has_extensions_ex(ext, text_extensions)) {
                entry->type = ENTRY_TYPE_TEXT;
            } else if (ext && file_has_extensions_ex(ext, music_extensions)) {
                entry->type = ENTRY_TYPE_MUSIC;
            } else if (ext && file_has_extensions_ex(ext, video_extensions)) {
                entry->type = ENTRY_TYPE_VIDEO;
            } else if (ext && file_has_extensions_ex(ext, archive_extensions)) {
                entry->type = ENTRY_TYPE_ARCHIVE;
            } else {
                entry->type = ENTRY_TYPE_OTHER;
            }

            entry->size = info.d_size;
            entry->index = menu->browser.entries;
            menu->browser.entries++;
        }

        result = dir_findnext(path_get(path), &info);
    }

    path_free(path);

    if (result < -1) {
        browser_list_free(menu);
        return true;
    }

    if (menu->browser.entries > 0) {
        menu->browser.selected = 0;
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    qsort(menu->browser.list, menu->browser.entries, sizeof(entry_t), compare_entry);

    return false;
}

static bool reload_directory (menu_t *menu) {
    int selected = menu->browser.selected;

    if (load_directory(menu)) {
        return true;
    }

    menu->browser.selected = selected;
    if (menu->browser.selected >= menu->browser.entries) {
        menu->browser.selected = menu->browser.entries - 1;
    }
    if ((menu->browser.selected < 0) && (menu->browser.entries > 0)) {
        menu->browser.selected = 0;
    }
    menu->browser.entry = menu->browser.selected >= 0 ? &menu->browser.list[menu->browser.selected] : NULL;

    return false;
}

static bool push_directory (menu_t *menu, char *directory, bool archive) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_push(menu->browser.directory, directory);

    if (archive ? load_archive(menu) : load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    path_free(previous_directory);

    return false;
}

static bool pop_directory (menu_t *menu) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_pop(menu->browser.directory);

    if (load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    for (uint16_t i = 0; i < menu->browser.entries; i++) {
        if (strcmp(menu->browser.list[i].name, path_last_get(previous_directory)) == 0) {
            menu->browser.selected = i;
            menu->browser.entry = &menu->browser.list[menu->browser.selected];
            break;
        }
    }

    path_free(previous_directory);

    return false;
}

static bool select_file (menu_t *menu, path_t *file) {
    path_t *previous_directory = path_clone(menu->browser.directory);

    path_free(menu->browser.directory);
    menu->browser.directory = path_clone(file);
    path_pop(menu->browser.directory);

    if (load_directory(menu)) {
        path_free(menu->browser.directory);
        menu->browser.directory = previous_directory;
        return true;
    }

    for (uint16_t i = 0; i < menu->browser.entries; i++) {
        if (strcmp(menu->browser.list[i].name, path_last_get(file)) == 0) {
            menu->browser.selected = i;
            menu->browser.entry = &menu->browser.list[menu->browser.selected];
            break;
        }
    }

    path_free(previous_directory);

    return false;
}

static void show_properties (menu_t *menu, void *arg) {
    menu->next_mode = menu->browser.entry->type == ENTRY_TYPE_ARCHIVED ? MENU_MODE_EXTRACT_FILE : MENU_MODE_FILE_INFO;
}

static void delete_entry (menu_t *menu, void *arg) {
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    if (remove(path_get(path))) {
        menu->browser.valid = false;
        if (menu->browser.entry->type == ENTRY_TYPE_DIR) {
            menu_show_error(menu, "无法删除目录\n目录可能非空");
        } else {
            menu_show_error(menu, "无法删除文件");
        }
        path_free(path);
        return;
    }

    path_free(path);

    if (reload_directory(menu)) {
        menu->browser.valid = false;
        menu_show_error(menu, "删除后无法刷新目录内容");
    }
}

static void extract_entry (menu_t *menu, void *arg) {
    menu->load_pending.extract_file = true;
    menu->next_mode = MENU_MODE_EXTRACT_FILE;
}

static void set_default_directory (menu_t *menu, void *arg) {
    free(menu->settings.default_directory);
    menu->settings.default_directory = strdup(strip_fs_prefix(path_get(menu->browser.directory)));
    settings_save(&menu->settings);
}

// SC64SS：从文件列表将 ROM 加入收藏夹；页脚会显示 2 秒操作结果
//（已添加到列表末尾、已经收藏，或收藏夹已满）。
static char favorite_notice[64];
static int favorite_notice_frames = 0;

static void add_favorite (menu_t *menu, void *arg) {
    (void) arg;
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
    bookkeeping_favorite_result_t result = bookkeeping_favorite_add(&menu->bookkeeping, path, NULL, BOOKKEEPING_TYPE_ROM);
    int position = bookkeeping_favorite_find(&menu->bookkeeping, path, NULL, BOOKKEEPING_TYPE_ROM) + 1;
    path_free(path);
    if (result == BOOKKEEPING_FAVORITE_FULL) {
        snprintf(favorite_notice, sizeof(favorite_notice), "收藏夹已满（%d）", FAVORITES_COUNT);
    } else if (result == BOOKKEEPING_FAVORITE_PRESENT) {
        snprintf(favorite_notice, sizeof(favorite_notice), "已在收藏夹中，第 %d 项", position);
    } else {
        snprintf(favorite_notice, sizeof(favorite_notice), "已添加到收藏夹，第 %d 项", position);
    }
    favorite_notice_frames = 120;
}

static component_context_menu_t rom_context_menu = {
    .list = {
        { .text = "查看属性", .action = show_properties },
        { .text = "添加到收藏夹", .action = add_favorite },
        { .text = "删除选中项", .action = delete_entry },
        { .text = "设为默认目录", .action = set_default_directory },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t entry_context_menu = {
    .list = {
        { .text = "查看属性", .action = show_properties },
        { .text = "删除选中项", .action = delete_entry },
        { .text = "设为默认目录", .action = set_default_directory },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t archive_context_menu = {
    .list = {
        { .text = "查看属性", .action = show_properties },
        { .text = "解压文件", .action = extract_entry },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

// 选中目录项的 R 键菜单：压缩包、ROM（SC64SS：含“添加到收藏夹”）或其他文件各有不同。
static component_context_menu_t *entry_context_menu_get (menu_t *menu) {
    if (menu->browser.archive) {
        return &archive_context_menu;
    }
    if (menu->browser.entry && (menu->browser.entry->type == ENTRY_TYPE_ROM)) {
        return &rom_context_menu;
    }
    return &entry_context_menu;
}

static void set_menu_next_mode (menu_t *menu, void *arg) {
    menu_mode_t next_mode = (menu_mode_t) (arg);
    menu->next_mode = next_mode;
}

// SC64SS：打开虚拟手柄记忆卡页面，显示所有游戏的记忆卡。
static void open_virtual_paks (menu_t *menu, void *arg) {
    (void) arg;
    menu->vpak_view.check_code = 0;
    menu->vpak_view.from_rom = false;
    menu->next_mode = MENU_MODE_VIRTUAL_PAK;
}

static component_context_menu_t settings_context_menu = {
    .list = {
        { .text = "记忆卡管理", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CONTROLLER_PAKFS) },
        { .text = "虚拟手柄记忆卡", .action = open_virtual_paks },
        { .text = "菜单设置", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_SETTINGS_EDITOR) },
        { .text = "时间(RTC)设置", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_RTC) },
        { .text = "关于菜单", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CREDITS) },
        { .text = "烧录卡信息", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_FLASHCART) },
        { .text = "N64 系统信息", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_SYSTEM_INFO) },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static void process (menu_t *menu) {
    if (ui_components_context_menu_process(menu, entry_context_menu_get(menu))) {
        return;
    }

    if (ui_components_context_menu_process(menu, &settings_context_menu)) {
        return;
    }

    int scroll_speed = menu->actions.go_fast ? 10 : 1;

    if (menu->browser.entries > 1) {
        if (menu->actions.go_up) {
            menu->browser.selected -= scroll_speed;
            if (menu->settings.wrap_file_list_scrolling) {
                // 越过开头时循环到列表末尾
                menu->browser.selected = (menu->browser.selected % menu->browser.entries + menu->browser.entries) % menu->browser.entries;
            } else {
                // 不循环时停在列表开头
                if (menu->browser.selected < 0) {
                    menu->browser.selected = 0;
                }
            }
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_down) {
            menu->browser.selected += scroll_speed;
            if (menu->settings.wrap_file_list_scrolling) {
                // 越过末尾时循环到列表开头
                menu->browser.selected = menu->browser.selected % menu->browser.entries;
            } else {
                // 不循环时停在列表末尾
                if (menu->browser.selected >= menu->browser.entries) {
                    menu->browser.selected = menu->browser.entries - 1;
                }
            }
            sound_play_effect(SFX_CURSOR);
        }
        menu->browser.entry = &menu->browser.list[menu->browser.selected];
    }

    if (menu->actions.enter && menu->browser.entry) {
        if (menu->load.rom_patch_selecting_rom &&
            menu->browser.entry->type != ENTRY_TYPE_DIR &&
            menu->browser.entry->type != ENTRY_TYPE_ROM) {
            sound_play_effect(SFX_ERROR);
            menu_show_error(menu, "请选择要打补丁的 N64 ROM");
            return;
        }
        sound_play_effect(SFX_ENTER);
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_ARCHIVE:
                if (push_directory(menu, menu->browser.entry->name, true)) {
                    menu->browser.valid = false;
                    menu_show_error(menu, (char *)"无法打开压缩包");
                }
                break;
            case ENTRY_TYPE_ARCHIVED:
                menu->next_mode = MENU_MODE_EXTRACT_FILE;
                break;
            case ENTRY_TYPE_DIR:
                if (push_directory(menu, menu->browser.entry->name, false)) {
                    menu->browser.valid = false;
                    menu_show_error(menu, (char *)"无法打开目录");
                }
                break;
            case ENTRY_TYPE_DISK:
                menu->next_mode = MENU_MODE_LOAD_DISK;
                break;
            case ENTRY_TYPE_EMULATOR:
                menu->next_mode = MENU_MODE_LOAD_EMULATOR;
                break;
            case ENTRY_TYPE_IMAGE:
                menu->next_mode = MENU_MODE_IMAGE_VIEWER;
                break;
            case ENTRY_TYPE_MUSIC:
                menu->next_mode = MENU_MODE_MUSIC_PLAYER;
                break;
            case ENTRY_TYPE_VIDEO:
                menu->next_mode = MENU_MODE_VIDEO_PLAYER;
                break;
            case ENTRY_TYPE_ROM:
                if (menu->load.rom_patch_selecting_rom) {
                    path_free(menu->load.rom_path);
                    menu->load.rom_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
                    menu->load.load_history_id = -1;
                    menu->load.load_favorite_id = -1;
                    menu->load.rom_patch_selecting_rom = false;
                    menu->load.rom_patch_rom_selected = true;
                    menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
                } else {
                    menu->next_mode = MENU_MODE_LOAD_ROM;
                }
                break;
            case ENTRY_TYPE_ROM_CHEAT:
                menu->datel_editor.standalone_path = path_clone_push(
                    menu->browser.directory, menu->browser.entry->name);
                menu->datel_editor.return_mode = MENU_MODE_BROWSER;
                menu->next_mode = MENU_MODE_DATEL_CODE_EDITOR;
                break;
            case ENTRY_TYPE_ROM_PATCH:
                path_free(menu->load.rom_patch_path);
                menu->load.rom_patch_path = path_clone_push(
                    menu->browser.directory, menu->browser.entry->name);
                menu->load.rom_patch_selecting_rom = true;
                menu->load.rom_patch_rom_selected = false;
                menu->next_mode = MENU_MODE_LOAD_ROM_PATCH;
                break;
            case ENTRY_TYPE_TEXT:
                menu->text_viewer.return_mode = MENU_MODE_BROWSER;
                menu->text_viewer.content = NULL;
                menu->next_mode = MENU_MODE_TEXT_VIEWER;
                break;
            default:
                menu->next_mode = MENU_MODE_FILE_INFO;
                break;
        }
    } else if ((menu->actions.lz_context && menu->load.rom_patch_selecting_rom) ||
               (menu->actions.back && menu->load.rom_patch_selecting_rom &&
                path_is_root(menu->browser.directory))) {
        path_free(menu->load.rom_patch_path);
        menu->load.rom_patch_path = NULL;
        menu->load.rom_patch_selecting_rom = false;
        menu->load.rom_patch_rom_selected = false;
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.back && !path_is_root(menu->browser.directory)) {
        if (pop_directory(menu)) {
            menu->browser.valid = false;
            menu_show_error(menu, (char *)"无法返回上一级目录");
        }
        sound_play_effect(SFX_EXIT);
    } else if (menu->actions.options && menu->browser.entry) {
        ui_components_context_menu_show(entry_context_menu_get(menu));
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.settings) {
        ui_components_context_menu_show(&settings_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_right) {
        menu->next_mode = MENU_MODE_HISTORY;
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        menu->next_mode = MENU_MODE_FAVORITE;
        sound_play_effect(SFX_CURSOR);
    }

    preview_follow(menu);               // SC64SS
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_common_draw(0);

    ui_components_layout_draw_tabbed();

    ui_components_file_list_set_width(preview_slot ? PREVIEW_LIST_W : 0);   // SC64SS
    ui_components_file_list_draw(
        menu->browser.list,
        menu->browser.entries,
        menu->browser.selected,
        LIST_ENTRIES,
        false,
        NULL,
        "** 空目录 **"
    );
    preview_draw();                                                          // SC64SS
    if (!preview_slot && browser_boxart && browser_boxart->state == BOXART_STATE_COMPLETED) {
        ui_components_boxart_draw_bottom_center(browser_boxart, BOXART_X + 20, BOXART_Y + 120);
    }
    if (!preview_slot && !browser_boxart && browser_label_thumbnail) {
        int x = BOXART_X + 20 - browser_label_thumbnail->width / 2;
        int y = BOXART_Y + 120 - browser_label_thumbnail->height;
        rdpq_mode_push();
        rdpq_set_mode_copy(true);
        rdpq_tex_blit(browser_label_thumbnail, x, y, NULL);
        rdpq_mode_pop();
    }

    const char *action = NULL;

    if (menu->load.rom_patch_selecting_rom && menu->browser.entry) {
        switch (menu->browser.entry->type) {
        case ENTRY_TYPE_DIR: action = "A：打开文件夹"; break;
            case ENTRY_TYPE_ROM: action = "A：选择 ROM"; break;
            default: action = "A：选择 ROM 文件"; break;
        }
    } else if (menu->browser.entry) {
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_DIR: action = "A：进入"; break;
            case ENTRY_TYPE_ROM: action = "A：加载"; break;
            case ENTRY_TYPE_DISK: action = "A：加载"; break;
            case ENTRY_TYPE_IMAGE: action = "A：查看"; break;
            case ENTRY_TYPE_TEXT: action = "A：浏览"; break;
            case ENTRY_TYPE_MUSIC: action = "A：播放"; break;
            case ENTRY_TYPE_VIDEO: action = "A：播放视频"; break;
            case ENTRY_TYPE_ARCHIVE: action = "A：打开"; break;
            default: action = "A：信息"; break;
        }
    }

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_LEFT, VALIGN_TOP,
        "%s\n%s\n"
        "^%02XB：返回^00",
        menu->browser.entries == 0 ? "" : action,
        menu->load.rom_patch_selecting_rom ? "^00L|Z：取消补丁^00" : "",
        path_is_root(menu->browser.directory) && !menu->load.rom_patch_selecting_rom
            ? STL_GRAY
            : STL_DEFAULT
    );

    ui_components_actions_bar_text_draw(
        STL_DEFAULT,
        ALIGN_RIGHT, VALIGN_TOP,
        "^%02XStart：设置^00\n"
        "^%02XR：选项^00",
        menu->browser.entries == 0 ? STL_GRAY : STL_DEFAULT
    );

    if (favorite_notice_frames > 0) {
        favorite_notice_frames--;
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s\n"
            "\n",
            favorite_notice
        );
    } else if (menu->current_time >= 0) {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s\n%s", "C-▼▲ 快速滚动 | ◀ 标签页 ▶",
            format_datetime(&menu->current_time)
        );
    } else {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s\n", "C-▼▲ 快速滚动 | ◀ 标签页 ▶"
        );
    }

    ui_components_context_menu_draw(entry_context_menu_get(menu));

    ui_components_context_menu_draw(&settings_context_menu);

    rdpq_detach_show();
}


static void reload_if_requested (menu_t *menu) {
    // An open archive keeps the request until the browser goes out of the archive
    if (!menu->browser.reload || menu->browser.archive) {
        return;
    }

    // An open context menu keeps the request, because its actions use the selected entry
    if ((entry_context_menu.row_selected >= 0) || (archive_context_menu.row_selected >= 0)) {
        return;
    }

    menu->browser.reload = false;
    if (reload_directory(menu)) {
        menu_show_error(
            menu,
            directory_entry_limit_exceeded
                ? "当前目录占用的内存超过 Jumper Pak 容量\n请改用 Expansion Pak"
                : "重新加载当前目录时发生错误"
        );
        menu->browser.valid = false;
    }
}

void view_browser_init (menu_t *menu) {
    if (!menu->browser.valid) {
        ui_components_context_menu_init(&entry_context_menu);
        ui_components_context_menu_init(&rom_context_menu);
        ui_components_context_menu_init(&archive_context_menu);
        ui_components_context_menu_init(&settings_context_menu);
        if (load_directory(menu)) {
            path_free(menu->browser.directory);
            menu->browser.directory = path_init(menu->storage_prefix, "");
            menu_show_error(menu, (char*)"打开目录失败");
        } else {
            menu->browser.valid = true;
        }
    }

    if (menu->browser.select_file) {
        if (select_file(menu, menu->browser.select_file)) {
            menu->browser.valid = false;
            menu_show_error(menu, (char*)"跳转到指定文件失败");
        }
        path_free(menu->browser.select_file);
        menu->browser.select_file = NULL;
    }

    if (menu->browser.reload) {
        menu->browser.reload = false;
        if (reload_directory(menu)) {
            menu_show_error(menu, (char*)"删除后无法刷新目录内容");
            menu->browser.valid = false;
        }
    }
}

void view_browser_display (menu_t *menu, surface_t *display) {
    // Files can change while the browser is on screen (see usb_comm.c)
    if (menu->browser.valid) {
        reload_if_requested(menu);
    }

    process(menu);

    draw(menu, display);

    if (menu->next_mode != MENU_MODE_BROWSER) {
        preview_drop();                 // SC64SS：释放解码器，供图片查看器使用
    }
}
