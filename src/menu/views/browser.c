/**
 * @file view_browser.c
 * @brief 鏂囦欢娴忚鍣ㄨ鍥撅紙鍙充晶鍘熺敓Boxart棰勮鍥?+ 瑙嗛鎾斁鏀寔锛?
 * @note 澶氳瑷€鐗堬細鎵€鏈?_T() 璋冪敤鍧囧湪鍑芥暟浣撳唴锛岃彍鍗曟枃鏈湪 init 鏃?strdup 濉厖
 */

#include <errno.h>
#include <miniz.h>
#include <miniz_zip.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../cart_load.h"
#include "../fonts.h"
#include "../png_decoder.h"
#include "../ui_components/constants.h"
#include "../zip_entry_count.h"
#include "../rom_info.h"
#include "utils/fs.h"
#include "views.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "../ui_components.h"
#include "../label_preview.h"
#include "../png_decoder.h"
#include "../lang.h"

/* =========================
   棰勮鍥撅細缂撳瓨 + 蹇€熷垏鎹紭鍖?
   ========================= */
#define BOXART_CACHE_MAX 1
#define BOXART_DISPLAY_W  320
#define BOXART_DISPLAY_H  320
#define BOXART_DISPLAY_TIME  350

typedef struct {
    char filename[512];
    component_boxart_t *boxart;
} boxart_cache_entry_t;

static boxart_cache_entry_t boxart_cache[BOXART_CACHE_MAX] = {0};

static boxart_cache_entry_t *browser_entry_t = NULL;
static entry_t *pending_preview_entry = NULL;
static entry_t *current_preview_entry = NULL;
static uint32_t preview_change_time = ~0;

/** @brief 压缩包扩展名 */
static const char *archive_extensions[] = { "zip", NULL };

/** @brief 金手指文件扩展名 */
static const char *cheat_extensions[] = {
    "cht", "cheats", "datel", "gameshark", NULL
};

/** @brief 64DD 纾佺洏闀滃儚鎵╁睍鍚?*/
static const char *disk_extensions[] = { "ndd", NULL };

/** @brief 妯℃嫙鍣?ROM 鎵╁睍鍚?*/
static const char *emulator_extensions[] = {"nes","fc","sfc","smc","fig","swc","gb","gbc","sms","gg","sg","chf", "rzx", "mx1", "mx2", "emu", NULL };

/** @brief 鍥剧墖鏂囦欢鎵╁睍鍚?*/
static const char *image_extensions[] = { "png", NULL };

/** @brief 闊充箰鏂囦欢鎵╁睍鍚?*/
static const char *music_extensions[] = { "mp3", NULL };

/** @brief N64 ROM 鎵╁睍鍚?*/
static const char *n64_rom_extensions[] = { "z64","n64","v64","rom", NULL };

/** @brief 瑙嗛鏂囦欢鎵╁睍鍚?*/
static const char *video_extensions[] = {
    "m1v", NULL
};

/** @brief 琛ヤ竵鏂囦欢鎵╁睍鍚?*/
static const char *patch_extensions[] = { "bps","ips","aps","ups","xdelta", NULL };

/** @brief 瀛樻。鏂囦欢鎵╁睍鍚?*/
static const char *save_extensions[] = { "sav","eep","sra","srm","fla", NULL };

/** @brief 鏂囨湰鏂囦欢鎵╁睍鍚?*/
static const char *text_extensions[] = { "txt","yml","yaml", NULL };

/** @brief ROM 元数据文件扩展名 */
static const char *rom_meta_extensions[] = { "meta","metadata", NULL };

#define ARCHIVE_MAX_ENTRIES_JUMPER_PAK 512
// Fixed cap keeps memory use predictable on 4MB systems when scanning huge folders.
#define DIRECTORY_MAX_ENTRIES_JUMPER_PAK 1024

static bool archive_entry_limit_exceeded = false;
static bool archive_entry_precheck_failed = false;
static bool directory_entry_limit_exceeded = false;

// SC64SS: a preview of the highlighted image, decoded in the background once the cursor has
// rested on it for a moment and drawn beside the list (which draws narrower meanwhile): a
// folder of screenshots can be looked through without opening each one.
#define PREVIEW_W       256
#define PREVIEW_H       192
#define PREVIEW_X1      (LIST_SCROLLBAR_X - 8)
#define PREVIEW_X0      (PREVIEW_X1 - PREVIEW_W)
#define PREVIEW_Y0      ((VISIBLE_AREA_Y0 + TAB_HEIGHT + LAYOUT_ACTIONS_SEPARATOR_Y) / 2 - PREVIEW_H / 2)
#define PREVIEW_Y1      (PREVIEW_Y0 + PREVIEW_H)
#define PREVIEW_LIST_W  (PREVIEW_X0 - 8 - VISIBLE_AREA_X0)

#define PREVIEW_CACHE   6                 // recent decodes kept: scrolling back over them is instant

static surface_t *preview_image = NULL;   // the one drawn: a cache entry's surface, or none
static int preview_shown = -1;            // the entry it belongs to
static int preview_index = -1;            // the entry whose decode is in flight (-1: none)
static bool preview_loading = false;
static bool preview_slot = false;         // the highlighted entry is an image: the list leaves the room
static int preview_rest_index = -1;       // the entry the cursor rests on ...
static int preview_rest = 0;              // ... and for how many frames
static int preview_failed = -1;           // an entry whose decode failed: not tried again
static struct { int index; surface_t *img; } preview_cache[PREVIEW_CACHE];
static int preview_cache_next = 0;        // the slot the next decode replaces (the oldest)

static void preview_abort (void) {
    if (preview_loading) {
        png_decoder_abort();
        preview_loading = false;
    }
    preview_index = -1;
}

// everything goes: the entries change under it, or the view ends (the decoder and the memory
// are the image viewer's then)
static void preview_drop (void) {
    preview_abort();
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
    if ((err != PNG_OK) || !decoded_image) {   // no preview for this entry; the one up is another's, so down it goes
        preview_failed = preview_index;
        preview_index = -1;
        preview_image = NULL;
        preview_shown = -1;
        return;
    }
    int k = preview_cache_next;
    preview_cache_next = (preview_cache_next + 1) % PREVIEW_CACHE;
    if (preview_cache[k].img) {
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
    int want = (menu->browser.valid && !menu->browser.archive && e && (e->type == ENTRY_TYPE_IMAGE)) ? menu->browser.selected : -1;
    preview_slot = (want >= 0);
    if (want < 0) {
        preview_abort();
        preview_image = NULL;
        preview_shown = -1;
        preview_rest = 0;
        return;
    }
    if (preview_shown == want) {
        if (preview_loading && (preview_index != want)) {
            preview_abort();            // (a decode for an entry the cursor left)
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
        return;                         // in flight: the last thumbnail stays up meanwhile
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
        return;                         // the cursor has to rest a moment (a fast scroll)
    }
    preview_abort();                    // whatever else was in flight
    path_t *path = path_clone_push(menu->browser.directory, e->name);
    preview_index = want;
    preview_loading = true;
    if (png_decoder_start(path_get(path), PREVIEW_W, PREVIEW_H, preview_callback, menu) != PNG_OK) {
        preview_loading = false;        // busy or out of memory: none for this one, this time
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
    // Windows garbage
    "/System Volume Information",
    // macOS garbage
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
    substr("desktop.ini"), // Windows Explorer settings
    substr("Thumbs.db"),   // Windows Explorer thumbnails
    substr(".DS_Store"),   // macOS Finder settings
};
#define HIDDEN_BASENAMES_COUNT (sizeof(hidden_basenames) / sizeof(hidden_basenames[0]))

static const struct substr hidden_prefixes[] = {
    substr("._"), // macOS "AppleDouble" metadata files
};
#define HIDDEN_PREFIXES_COUNT (sizeof(hidden_prefixes) / sizeof(hidden_prefixes[0]))

// static bool file_is_fat_hidden (const char *full_path) {
//     struct stat st;
    
//     if (stat(full_path, &st) == 0) {
//         return FAT_ATTR_IS_HID(&st);
//     }
    
//     return false;
// }

static bool path_is_hidden (path_t *path) {
    char *stripped_path = strip_fs_prefix(path_get(path));

    // Check for hidden files based on full path
    for (size_t i = 0; hidden_root_paths[i] != NULL; i++) {
        if (strcmp(stripped_path, hidden_root_paths[i]) == 0) {
            return true;
        }
    }

    char *basename = file_basename(stripped_path);
    size_t basename_len = strlen(basename);

    // Check for hidden files based on filename
    for (size_t i = 0; i < HIDDEN_BASENAMES_COUNT; i++) {
        if (basename_len == hidden_basenames[i].len &&
            strncmp(basename, hidden_basenames[i].str, hidden_basenames[i].len) == 0) {
            return true;
        }
    }
    
    // Check for hidden files based on filename prefix
    for (size_t i = 0; i < HIDDEN_PREFIXES_COUNT; i++) {
        if (basename_len > hidden_prefixes[i].len &&
            strncmp(basename, hidden_prefixes[i].str, hidden_prefixes[i].len) == 0) {
            return true;
        }
    }

    // if (file_is_fat_hidden(path_get(path))) {
    //     return true;
    // }

    return false;
}


/* =========================
   预览清理
   ========================= */
static void preview_cleanup(void) {
    browser_entry_t = NULL;
    pending_preview_entry = NULL;
    current_preview_entry = NULL;
}

/* =========================
   鏍囪寰呭姞杞斤細蹇€熷垏鎹㈢洿鎺ヨ鐩栵紝鍙繚鐣欐渶鍚庝竴椤?
   ========================= */
static void browser_mark_preview_pending(menu_t *menu, entry_t *entry) {
    if (!menu->settings.preview_enabled || !entry) {
        preview_cleanup();
        return;
    }
    if (entry == current_preview_entry) return;

    // 鐩存帴瑕嗙洊 鈫?蹇€熷垏鎹㈠彧淇濈暀鏈€鍚庝竴涓?
    pending_preview_entry = entry;
}

/**
 * @brief PNG 解码完成后的回调函数
 *
 * 褰?PNG 瑙ｇ爜瀹屾垚鏃讹紝鐢辫В鐮佸櫒璋冪敤姝ゅ嚱鏁般€?
 *
 * @param err 瑙ｇ爜閿欒鐮?
 * @param decoded_image 解码后的图像表面
 * @param callback_data 鎸囧悜 boxart 缁勪欢鐨勬寚閽?
 */
static void decoder_callback(
    png_err_t err,
    surface_t *decoded_image,
    void *callback_data) {

    bool isFind = false;
    component_boxart_t *boxart = (component_boxart_t *)callback_data;
    for (int i = 0; i < BOXART_CACHE_MAX; i++) 
    {
        if (boxart_cache[i].boxart == boxart) 
        {
            isFind = true;
            break;
        }
    }

    if(!isFind)
    {//宸茶閲婃斁浜?
        if (decoded_image) 
        {
            surface_free(decoded_image);
            free(decoded_image);
        }
        return;
    }

    boxart->image = decoded_image;
    if(err == PNG_OK)
    {
        boxart->state = BOXART_STATE_COMPLETED;
    }
    else if(err == PNG_ERR_ABORTED)
    {
        boxart->state = BOXART_STATE_ABORTED;//中断
    }
    else
    {
        boxart->state = BOXART_STATE_FAILED;
    }
}

/**
 * @brief 浠庢寚瀹氬浘鐗囪矾寰勫垵濮嬪寲骞跺姞杞芥父鎴忓皝闈㈢粍浠?
 * 
 * @param Img_path 灏侀潰鍥剧墖鐨勫畬鏁磋矾寰勶紙.png锛?
 * @param current_image_view 需要加载的图片显示类型
 * @return component_boxart_t* 鍒濆鍖栧畬鎴愮殑灏侀潰缁勪欢鎸囬拡锛屽け璐ヨ繑鍥?NULL
 */
static component_boxart_t *ui_components_boxart_init_from_rom_path(char *Img_path)
{
    // 鍒嗛厤灏侀潰缁勪欢缁撴瀯浣撳唴瀛?
    component_boxart_t *b;
    if ((b = calloc(1, sizeof(component_boxart_t))) == NULL) {
        return NULL;
    }

    // 鏍囪灏侀潰姝ｅ湪鍔犺浇鐘舵€?
    b->state = BOXART_STATE_LOADING;
    b->image = NULL;
    //debugf("自定义封面路径：%s\n", Img_path);

    png_err_t err = png_decoder_start(
            Img_path,
            BOXART_DISPLAY_W,
            BOXART_DISPLAY_H,
            decoder_callback,
            b);
    // ------------------------------
    // 3. 启动异步加载
    // ------------------------------
    if (err != PNG_OK) 
    {
        b->state = BOXART_STATE_FAILED;
    }

    // 鍔犺浇澶辫触锛岄噴鏀惧唴瀛?
    //free(boxart);
    return b;
}

/* =========================
   涓€姝ュ姞杞斤細浼樺厛缂撳瓨 鈫?鏃犵紦瀛樻墠鍔犺浇
   ========================= */
static component_boxart_t *browser_preview_from_a3d(menu_t *menu, entry_t *entry) {
    char *label_name = entry->name;
    bool is_disk = (entry->type == ENTRY_TYPE_DISK);
    path_t *rom_path = path_clone_push(menu->browser.directory, label_name);
    char label_png[1024] = {0};
    component_boxart_t *boxart = NULL;

    if (label_preview_find_png(menu->storage_prefix, label_name, is_disk, label_png, sizeof(label_png))) {
        boxart = ui_components_boxart_init_from_rom_path(label_png);
    } else if (entry->type == ENTRY_TYPE_ROM) {
        surface_t *label_img = label_preview_load_labels_db(menu->storage_prefix, path_get(rom_path));
        if (label_img) {
            component_boxart_t *b = calloc(1, sizeof(component_boxart_t));
            if (b) {
                b->state = BOXART_STATE_COMPLETED;
                b->image = label_img;
                boxart = b;
            } else {
                surface_free(label_img);
                free(label_img);
            }
        }
    }
    path_free(rom_path);
    return boxart;
}

static component_boxart_t *browser_preview_from_boxart(menu_t *menu, entry_t *entry) {
    char boxart_path[1024] = {0};
    const char *dir = path_get(menu->browser.directory);
    const char *name = entry->name;
    size_t dir_len = strlen(dir);
    const char *dot = strrchr(name, '.');
    size_t base_name_len = dot ? (size_t)(dot - name) : strlen(name);
    size_t total_len = dir_len + 8 + base_name_len + 4 + 1;
    if (total_len >= sizeof(boxart_path)) return NULL;

    char *ptr = boxart_path;
    memcpy(ptr, dir, dir_len); ptr += dir_len;
    memcpy(ptr, "/boxart/", 8); ptr += 8;
    memcpy(ptr, name, base_name_len); ptr += base_name_len;
    memcpy(ptr, ".png", 4); ptr += 4;
    *ptr = '\0';

    if (!file_exists(boxart_path)) return NULL;
    return ui_components_boxart_init_from_rom_path(boxart_path);
}

static void browser_do_load_preview(menu_t *menu) {
    if (!pending_preview_entry) return;
    if (pending_preview_entry == current_preview_entry) return;

    uint32_t now = get_ticks();

    // 鍙鐞?ROM/妯℃嫙鍣?
    bool previewable = pending_preview_entry->type == ENTRY_TYPE_ROM ||
                       pending_preview_entry->type == ENTRY_TYPE_EMULATOR ||
                       pending_preview_entry->type == ENTRY_TYPE_DISK;
    if (!previewable)
    {
        preview_change_time = now;
        current_preview_entry = pending_preview_entry;
        pending_preview_entry = NULL;
        browser_entry_t = NULL;
        return;
    }

    if (now - preview_change_time < BOXART_DISPLAY_TIME)
        return;

    preview_change_time = now;
    current_preview_entry = pending_preview_entry;
    pending_preview_entry = NULL;
    browser_entry_t = NULL;

    browser_entry_t = &boxart_cache[0];
    ui_components_boxart_free(browser_entry_t->boxart);
    browser_entry_t->boxart = NULL;

    component_boxart_t *preview = NULL;
    if (menu->settings.preview_type == 1) {
        preview = browser_preview_from_a3d(menu, menu->browser.entry);
        if (!preview) preview = browser_preview_from_boxart(menu, menu->browser.entry);
    } else {
        preview = browser_preview_from_boxart(menu, menu->browser.entry);
        if (!preview) preview = browser_preview_from_a3d(menu, menu->browser.entry);
    }
    browser_entry_t->boxart = preview;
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
        } else if (a->type == ENTRY_TYPE_ROM_META) {
            return -1;
        } else if (b->type == ENTRY_TYPE_ROM_META) {
            return 1;
        }
    }

    return strcasecmp((const char *) (a->name), (const char *) (b->name));
}

static void browser_list_free (menu_t *menu) {
    preview_cleanup();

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

    preview_drop();                     // SC64SS: the entries change under it
    browser_list_free(menu);
    directory_entry_limit_exceeded = false;

    path_t *path = path_clone(menu->browser.directory);

    result = dir_findfirst(path_get(path), &info);

    while (result == 0) {
        bool hide = false;
        const char *ext = NULL; // 绉诲埌寰幆鍐咃紝姣忎釜鏂囦欢鍗曠嫭鑾峰彇鎵╁睍鍚?

        if (!menu->settings.show_protected_entries) {
            path_push(path, info.d_name);
            hide = path_is_hidden(path);
            path_pop(path);
        }

        // 鍙鏂囦欢鑾峰彇鎵╁睍鍚嶏紝鐩綍涓嶉渶瑕?
        if (info.d_type != DT_DIR) {
            ext = file_get_extension(info.d_name);
        }

        // 闅愯棌 saves 鏂囦欢澶?
        if (!hide && !menu->settings.show_saves_folder) {
            if (strcmp(info.d_name, SAVE_DIRECTORY_NAME) == 0) {
                hide = true;
            }
        }

        // 隐藏存档文件
        if (!hide && !menu->settings.show_save_files) {
            if (ext && file_has_extensions_ex(ext, save_extensions)) {
                hide = true;
            }
        }

        // 闅愯棌閲戞墜鎸囨枃浠?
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

            if (info.d_type == DT_DIR) entry->type = ENTRY_TYPE_DIR;
            else if (ext) {
                if (file_has_extensions_ex(ext, n64_rom_extensions)) entry->type = ENTRY_TYPE_ROM;
                else if (file_has_extensions_ex(ext, disk_extensions)) entry->type = ENTRY_TYPE_DISK;
                else if (file_has_extensions_ex(ext, patch_extensions)) entry->type = ENTRY_TYPE_ROM_PATCH;
                else if (file_has_extensions_ex(ext, cheat_extensions)) entry->type = ENTRY_TYPE_ROM_CHEAT;
                else if (file_has_extensions_ex(ext, emulator_extensions)) entry->type = ENTRY_TYPE_EMULATOR;
                else if (file_has_extensions_ex(ext, save_extensions)) entry->type = ENTRY_TYPE_SAVE;
                else if (file_has_extensions_ex(ext, image_extensions)) entry->type = ENTRY_TYPE_IMAGE;
                else if (file_has_extensions_ex(ext, text_extensions)) entry->type = ENTRY_TYPE_TEXT;
                else if (file_has_extensions_ex(ext, music_extensions)) entry->type = ENTRY_TYPE_MUSIC;
        else if (file_has_extensions_ex(ext, video_extensions)) entry->type = ENTRY_TYPE_VIDEO;
                else if (file_has_extensions_ex(ext, archive_extensions)) entry->type = ENTRY_TYPE_ARCHIVE;
                else if (file_has_extensions_ex(ext, rom_meta_extensions)) entry->type = ENTRY_TYPE_ROM_META;
                else entry->type = ENTRY_TYPE_OTHER;
            } else entry->type = ENTRY_TYPE_OTHER;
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
        browser_mark_preview_pending(menu, menu->browser.entry);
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
    menu->browser.entry = menu->browser.selected >= 0 ? &menu->browser.list[menu->browser.selected] : NULL;
    browser_mark_preview_pending(menu, menu->browser.entry);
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
            browser_mark_preview_pending(menu, menu->browser.entry);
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
            browser_mark_preview_pending(menu, menu->browser.entry);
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
        menu_show_error(menu, (char*)(menu->browser.entry->type == ENTRY_TYPE_DIR
            ? _T(STR_ERR_DELETE_DIR) : _T(STR_ERR_DELETE_FILE)));
        path_free(path); return;
    }

    path_free(path);

    if (reload_directory(menu)) {
        menu->browser.valid = false;
        menu_show_error(menu, (char*)_T(STR_ERR_REFRESH));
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

// SC64SS: Add to favorites from the file list, for a ROM; the footer says for two seconds what
// it did (added at the end of the list, already there, or the list full)
static char favorite_notice[64];
static int favorite_notice_frames = 0;

static void add_favorite (menu_t *menu, void *arg) {
    (void) arg;
    path_t *path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
    bookkeeping_favorite_result_t result = bookkeeping_favorite_add(&menu->bookkeeping, path, NULL, BOOKKEEPING_TYPE_ROM);
    int position = bookkeeping_favorite_find(&menu->bookkeeping, path, NULL, BOOKKEEPING_TYPE_ROM) + 1;
    path_free(path);
    if (result == BOOKKEEPING_FAVORITE_FULL) {
        snprintf(favorite_notice, sizeof(favorite_notice), "Favorites are full (%d)", FAVORITES_COUNT);
    } else if (result == BOOKKEEPING_FAVORITE_PRESENT) {
        snprintf(favorite_notice, sizeof(favorite_notice), "Already in favorites, number %d", position);
    } else {
        snprintf(favorite_notice, sizeof(favorite_notice), "Added to favorites, number %d", position);
    }
    favorite_notice_frames = 120;
}

static component_context_menu_t rom_context_menu = {
    .list = {
        { .text = "Show entry properties", .action = show_properties },
        { .text = "Add to favorites", .action = add_favorite },
        { .text = "Delete selected entry", .action = delete_entry },
        { .text = "Set current directory as default", .action = set_default_directory },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t entry_context_menu = {
    .list = {
        { NULL, show_properties,       NULL },
        { NULL, delete_entry,          NULL },
        { NULL, set_default_directory, NULL },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

static component_context_menu_t archive_context_menu = {
    .list = {
        { NULL, show_properties, NULL },
        { NULL, extract_entry,   NULL },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

// the R menu for the selected entry: an archive's, a ROM's (SC64SS: with Add to favorites) or any other file's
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

// SC64SS: the virtual Controller Paks view, every game's pak
static void open_virtual_paks (menu_t *menu, void *arg) {
    (void) arg;
    menu->vpak_view.check_code = 0;
    menu->vpak_view.from_rom = false;
    menu->next_mode = MENU_MODE_VIRTUAL_PAK;
}

static component_context_menu_t settings_context_menu = {
    .list = {
        { .text = "Controller Pak manager", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CONTROLLER_PAKFS) },
        { .text = "Virtual Controller Paks", .action = open_virtual_paks },
        { .text = "Menu settings", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_SETTINGS_EDITOR) },
        { .text = "Time (RTC) settings", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_RTC) },
        { .text = "Menu information", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_CREDITS) },
        { .text = "Flashcart information", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_FLASHCART) },
        { .text = "N64 information", .action = set_menu_next_mode, .arg = (void *) (MENU_MODE_SYSTEM_INFO) },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

/* =========================
   输入处理
   ========================= */
static void process(menu_t *menu) {
    if (ui_components_context_menu_process(menu, entry_context_menu_get(menu))) return;
    if (ui_components_context_menu_process(menu, &settings_context_menu)) return;

    int sp = menu->actions.go_fast ? 10 : 1;
    int old = menu->browser.selected;
    int total = menu->browser.entries;

    if (menu->actions.go_up) {
        menu->browser.selected -= sp;
        if (menu->browser.selected < 0 && total > 0)
            menu->browser.selected = total - 1;
        sound_play_effect(SFX_CURSOR);
    }
    if (menu->actions.go_down) {
        menu->browser.selected += sp;
        if (menu->browser.selected >= total && total > 0)
            menu->browser.selected = 0;
        sound_play_effect(SFX_CURSOR);
    }
    if (total == 0) {
        menu->browser.selected = -1;
    }
    if (old != menu->browser.selected) {
        menu->browser.entry = menu->browser.selected >= 0 ? &menu->browser.list[menu->browser.selected] : NULL;
        browser_mark_preview_pending(menu, menu->browser.entry);
    }

    if (menu->actions.enter && menu->browser.entry) {
        sound_play_effect(SFX_ENTER);
        switch (menu->browser.entry->type) {
            case ENTRY_TYPE_ARCHIVE:
                if (push_directory(menu, menu->browser.entry->name, true)) {
                    menu->browser.valid = false;
                    menu_show_error(menu, (char*)_T(STR_ERR_OPEN_ARCHIVE));
                }
                break;
            case ENTRY_TYPE_ARCHIVED:
                menu->next_mode = MENU_MODE_EXTRACT_FILE;
                break;
            case ENTRY_TYPE_DIR:
                if (push_directory(menu, menu->browser.entry->name, false)) {
                    menu->browser.valid = false;
                    menu_show_error(menu, (char*)_T(STR_ERR_OPEN_DIR));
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
                menu->next_mode = MENU_MODE_LOAD_ROM;
                break;
            case ENTRY_TYPE_ROM_CHEAT:
                menu->next_mode = MENU_MODE_FILE_INFO; // FIXME: Implement MENU_MODE_LOAD_ROM_CHEAT.
                break;
            case ENTRY_TYPE_ROM_PATCH:
                menu->next_mode = MENU_MODE_FILE_INFO; // FIXME: Implement MENU_MODE_LOAD_ROM_PATCH.
                break;
            case ENTRY_TYPE_TEXT:
                menu->next_mode = MENU_MODE_TEXT_VIEWER;
                break;
            case ENTRY_TYPE_ROM_META:
                menu->next_mode = MENU_MODE_FILE_INFO; // FIXME: Implement MENU_MODE_LOAD_ROM_META.
                break;

            default:
                menu->next_mode = MENU_MODE_FILE_INFO;
                break;
        }
    } else if (menu->actions.back && !path_is_root(menu->browser.directory)) {
        if (pop_directory(menu)) {
            menu->browser.valid = false;
            menu_show_error(menu, (char*)_T(STR_ERR_GO_BACK));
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

/* =========================
   绘制UI
   ========================= */
static const char* get_act_text(entry_type_t type) {
    switch (type) {
        case ENTRY_TYPE_DIR:    return _T(STR_ACT_ENTER);
        case ENTRY_TYPE_ROM:    return _T(STR_ACT_LOAD);
        case ENTRY_TYPE_DISK:   return _T(STR_ACT_LOAD);
        case ENTRY_TYPE_IMAGE:  return _T(STR_ACT_VIEW);
        case ENTRY_TYPE_TEXT:   return _T(STR_ACT_BROWSE);
        case ENTRY_TYPE_MUSIC:  return _T(STR_ACT_PLAY);
        case ENTRY_TYPE_ARCHIVE:return _T(STR_ACT_OPEN);
        case ENTRY_TYPE_VIDEO:  return _T(STR_ACT_PLAY_VIDEO);
        default:                return _T(STR_ACT_INFO);
    }
}

static void draw(menu_t *menu, surface_t *d) {
    browser_do_load_preview(menu);
    rdpq_attach(d, NULL);

    ui_components_background_draw();

    ui_components_tabs_common_draw(0);

    ui_components_layout_draw_tabbed();

    ui_components_file_list_set_width(preview_slot ? PREVIEW_LIST_W : 0);   // SC64SS
    ui_components_file_list_draw(menu->browser.list, menu->browser.entries, menu->browser.selected);
    preview_draw();                                                          // SC64SS

    const char *act = get_act_text(
        menu->browser.entry ? menu->browser.entry->type : 0);

    ui_components_actions_bar_text_draw(
    STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
    "%s\n^%02X%s^00",
    menu->browser.entries == 0 ? "" : act,
    path_is_root(menu->browser.directory) ? STL_GRAY : STL_DEFAULT,
    _T(STR_ROM_ACT_BACK));

    ui_components_actions_bar_text_draw(
        STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
        "^%02X%s^00\n^%02X%s^00",
        menu->browser.entries == 0 ? STL_GRAY : STL_DEFAULT, _T(STR_BAR_SETTINGS),
        menu->browser.entries == 0 ? STL_GRAY : STL_DEFAULT, _T(STR_BAR_OPTIONS));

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
            STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
            "%s\n%s", _T(STR_BAR_SCROLL_TABS),
            format_datetime(&menu->current_time));
    } else {
        ui_components_actions_bar_text_draw(
            STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
            "%s\n", _T(STR_BAR_SCROLL_TABS));
    }

    if (browser_entry_t && browser_entry_t->boxart &&
        browser_entry_t->boxart->state == BOXART_STATE_COMPLETED)
        ui_components_boxart_draw_bottom_center(
            browser_entry_t->boxart, BOXART_X + 20, BOXART_Y + 120);

    ui_components_context_menu_draw(entry_context_menu_get(menu));

    ui_components_context_menu_draw(&settings_context_menu);

    rdpq_detach_show();
}

void view_browser_text_init(void) {
    entry_context_menu.list[0].text = strdup(_T(STR_CTX_PROPERTIES));
    entry_context_menu.list[1].text = strdup(_T(STR_CTX_DELETE));
    entry_context_menu.list[2].text = strdup(_T(STR_CTX_SET_DEFAULT_DIR));

    archive_context_menu.list[0].text = strdup(_T(STR_CTX_PROPERTIES));
    archive_context_menu.list[1].text = strdup(_T(STR_CTX_EXTRACT));

    settings_context_menu.list[0].text = strdup(_T(STR_MENU_CONTROLLER_PAK));
    settings_context_menu.list[1].text = strdup("Virtual Controller Paks");
    settings_context_menu.list[2].text = strdup(_T(STR_MENU_SETTINGS));
    settings_context_menu.list[3].text = strdup(_T(STR_MENU_RTC));
    settings_context_menu.list[4].text = strdup(_T(STR_MENU_ABOUT));
    settings_context_menu.list[5].text = strdup(_T(STR_MENU_FLASHCART));
    settings_context_menu.list[6].text = strdup(_T(STR_MENU_SYSTEM_INFO));
}

/* =========================
   瑙嗗浘鍒濆鍖?
   ========================= */
void view_browser_init(menu_t *menu) {
    if (!menu->browser.valid) {
        ui_components_context_menu_init(&entry_context_menu);
        ui_components_context_menu_init(&rom_context_menu);
        ui_components_context_menu_init(&archive_context_menu);
        ui_components_context_menu_init(&settings_context_menu);
        if (load_directory(menu)) {
            path_free(menu->browser.directory);
            menu->browser.directory = path_init(menu->storage_prefix, "");
            menu_show_error(menu, (char*)_T(STR_ERR_DIR_FAILED));
        } else {
            menu->browser.valid = true;
        }
    }

    if (menu->browser.select_file) {
        if (select_file(menu, menu->browser.select_file)) {
            menu->browser.valid = false;
            menu_show_error(menu, (char*)_T(STR_ERR_JUMP_FILE));
        }
        path_free(menu->browser.select_file);
        menu->browser.select_file = NULL;
    }

    if (menu->browser.reload) {
        menu->browser.reload = false;
        if (reload_directory(menu)) {
            menu_show_error(menu, (char*)_T(STR_ERR_REFRESH));
            menu->browser.valid = false;
        }
    }
}

void view_browser_display (menu_t *menu, surface_t *display) {
    process(menu);

    draw(menu, display);

    if (menu->next_mode != MENU_MODE_BROWSER) {
        preview_drop();                 // SC64SS: the decoder is free for the next view (the image viewer)
    }
}
