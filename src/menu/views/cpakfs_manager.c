/**
 * @file view_controller_pakfs.c
 * @brief 手柄记忆卡管理器主界面
 */

#include <stdbool.h>
#include <stdio.h>
#include <libdragon.h>
#include "views.h"
#include "../sound.h"
#include "../fonts.h"
#include <errno.h>
#include <dir.h>
#include "utils/fs.h"
#include "utils/cpakfs_utils.h"

#include <stdarg.h>

#include "../ui_components/constants.h"

/* =========================
   常量定义
   ========================= */

#define MAX_STRING_LENGTH 62

/** @brief 手柄记忆卡单块容量（32 KB） */
#define MEMPAK_BANK_SIZE 32768

/** @brief 手柄记忆卡完整镜像扩展名 */
#define CPAK_EXTENSION ".pak"

/** @brief 手柄记忆卡存档项镜像扩展名 */
#define CPAK_NOTE_EXTENSION ".paknote"

/* =========================
   全局状态
   ========================= */

/** @brief 是否启用 RTC（用于生成时间戳文件名） */
static bool use_rtc;

/** @brief 格式化后的日期时间字符串 */
static char string_datetime_cpak[26];

/** @brief 错误提示信息 */
static char failure_message_note[255];

/** @brief 当前选中的控制器端口（0–3） */
static int16_t controller_selected = 0;

/** @brief 当前选中的存档项索引 */
static int16_t index_selected = 0;

/** @brief 各端口挂载 / 存在 / 损坏状态 */
static bool mounted[4] = { false, false, false, false };
static bool has_pak[4] = { false, false, false, false };
static bool corrupted[4] = { false, false, false, false };
static bool generic_serial[4] = { false, false, false, false };
static bool serial_repair_needed[4] = { false, false, false, false };
static bool serial_checked[4] = { false, false, false, false };

/** @brief 各端口手柄记忆卡状态信息 */
static cpakfs_stats_t stats_per_port[4];

/* =========================
   界面与流程状态
   ========================= */

static bool has_mem = false;
static bool corrupted_pak = false;
static bool unmounted = false;
static bool ctr_p_data_loop = false;

static cpakfs_stats_t cpakfs_stats;
static dir_t dir_entry;

static bool process_complete_full_dump = false;
static bool process_complete_note_dump = false;
static bool process_complete_format = false;
static bool process_complete_delete = false;
static bool process_complete_serial_repair = false;
static bool error_message_displayed = false;

/* =========================
   存档项列表数据
   ========================= */

static char controller_pak_name_notes[MAX_NUM_NOTES][MAX_STRING_LENGTH];
static char controller_pak_name_notes_bank_size[MAX_NUM_NOTES][6];

static cpakfs_path_strings_t cpakfs_path_strings[MAX_NUM_NOTES];

/* =========================
   确认对话框状态
   ========================= */

static bool show_complete_dump_confirm_message = false;
static bool show_single_note_dump_confirm_message = false;
static bool show_single_note_delete_confirm_message = false;
static bool show_format_controller_pak_confirm_message = false;
static bool show_serial_repair_confirm_message = false;
static bool show_complete_write_confirm_message = false;
static bool show_single_note_write_info_message = false;

/* =========================
   操作触发状态
   ========================= */

static bool start_complete_dump = false;
static bool start_single_note_dump = false;
static bool start_single_note_delete = false;
static bool start_format_controller_pak = false;
static bool start_serial_repair = false;

/* =========================
   路径定义
   ========================= */

static char *CPAK_PATH = "sd:/cpak_saves";
static char *CPAK_NOTES_PATH = "sd:/cpak_saves/notes";

/* =========================
   工具函数
   ========================= */

/** @brief 重置所有流程与错误状态 */
static void reset_vars(void) {
    has_mem = false;
    corrupted_pak = false;
    ctr_p_data_loop = false;

    show_complete_dump_confirm_message = false;
    show_single_note_dump_confirm_message = false;
    show_single_note_delete_confirm_message = false;
    show_format_controller_pak_confirm_message = false;
    show_serial_repair_confirm_message = false;
    show_complete_write_confirm_message = false;
    show_single_note_write_info_message = false;

    start_complete_dump = false;
    start_single_note_dump = false;
    start_single_note_delete = false;
    start_format_controller_pak = false;
    start_serial_repair = false;

    process_complete_full_dump = false;
    process_complete_note_dump = false;
    process_complete_format = false;
    process_complete_delete = false;
    process_complete_serial_repair = false;

    error_message_displayed = false;
}

/** @brief 获取当前 RTC 时间字符串 */
static void get_rtc_time(char *formatted_time) {
    time_t t = time(NULL);
    struct tm tm = *localtime(&t);

    sprintf(formatted_time, "%04d-%02d-%02d_%02d%02d%02d",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static void free_controller_pak_name_notes() {
    for (int i = 0; i < MAX_NUM_NOTES; ++i) {
        snprintf(controller_pak_name_notes[i], sizeof(controller_pak_name_notes[i]), " ");
        snprintf(controller_pak_name_notes_bank_size[i], sizeof(controller_pak_name_notes_bank_size[i]), " ");
        snprintf(cpakfs_path_strings[i].gamecode, sizeof(cpakfs_path_strings[i].gamecode), " ");
        snprintf(cpakfs_path_strings[i].pubcode, sizeof(cpakfs_path_strings[i].pubcode), " ");
        snprintf(cpakfs_path_strings[i].filename, sizeof(cpakfs_path_strings[i].filename), " ");
        snprintf(cpakfs_path_strings[i].ext, sizeof(cpakfs_path_strings[i].ext), " ");
    }
}

static void check_accessories(int controller) {
    bool was_present = has_pak[controller];

    joypad_accessory_type_t acc = joypad_get_accessory_type(controller);
    bool present = (acc == JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK);
    has_pak[controller] = present;

    if (!present) {
        if (mounted[controller]) {
            cpakfs_unmount(controller);
            mounted[controller] = false;
        }
        corrupted[controller] = false;
        generic_serial[controller] = false;
        serial_repair_needed[controller] = false;
        serial_checked[controller] = false;
        memset(&stats_per_port[controller], 0,
               sizeof(stats_per_port[controller]));
        if (was_present) {
            free_controller_pak_name_notes();
            ctr_p_data_loop = false;
        }
        return;
    }

    if (!mounted[controller]) {
        corrupted[controller] =
            (mount_cpakfs(controller) < 0);
        if (!corrupted[controller]) {
            cpakfs_get_stats(controller,
                             &stats_per_port[controller]);
            mounted[controller] = true;
        }
        uint8_t serial[CPAKFS_SERIAL_SIZE];
        serial_checked[controller] = cpakfs_get_serial(controller, serial) == 0;
        if (serial_checked[controller]) {
            generic_serial[controller] = cpakfs_serial_is_generic(serial);
            serial_repair_needed[controller] =
                cpakfs_serial_needs_repair(controller);
        }
    } else {
        if (!corrupted[controller]) {
            cpakfs_get_stats(controller,
                             &stats_per_port[controller]);
        }
        if (!serial_checked[controller]) {
            uint8_t serial[CPAKFS_SERIAL_SIZE];
            serial_checked[controller] = cpakfs_get_serial(controller, serial) == 0;
            if (serial_checked[controller]) {
                generic_serial[controller] = cpakfs_serial_is_generic(serial);
                serial_repair_needed[controller] =
                    cpakfs_serial_needs_repair(controller);
            }
        }
    }

    has_mem = has_pak[controller];
    corrupted_pak = corrupted[controller];
    cpakfs_stats = stats_per_port[controller];

    if (!was_present && present) {
        free_controller_pak_name_notes();
        ctr_p_data_loop = false;
    }
}

/* =========================
   操作：格式化手柄记忆卡
   ========================= */

static void format_controller_pak(void) {
    reset_vars();

    snprintf(failure_message_note,
             sizeof(failure_message_note), " ");

    int res = cpakfs_format(controller_selected, false);
    if (res < 0) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "控制器 %d 格式化失败！\n错误码：%d",
                 controller_selected + 1, res);
        error_message_displayed = true;
    }

    cpakfs_unmount(controller_selected);
    mounted[controller_selected] = false;
    has_pak[controller_selected] = false;
    corrupted[controller_selected] = false;
    process_complete_format = true;
}

/* =========================
   上下文菜单
   ========================= */

static void active_single_note_delete_message(
    menu_t *menu, void *arg) {
    show_single_note_delete_confirm_message = true;
}

static void active_format_controller_pak_message(
    menu_t *menu, void *arg) {
    show_format_controller_pak_confirm_message = true;
}

static void active_repair_controller_pak_serial_message(
    menu_t *menu, void *arg) {
    (void)menu;
    (void)arg;
    if (!serial_repair_needed[controller_selected]) {
        snprintf(failure_message_note, sizeof(failure_message_note),
                 "该手柄记忆卡的序列号无需修复。");
        error_message_displayed = true;
        return;
    }
    show_serial_repair_confirm_message = true;
}

static void active_restore_controller_pak_message(
    menu_t *menu, void *arg) {
    show_complete_write_confirm_message = true;
}

static void active_restore_controller_pak_note_message(
    menu_t *menu, void *arg) {
    show_single_note_write_info_message = true;
}

static component_context_menu_t options_context_menu = {
    .list = {
        { "格式化手柄记忆卡", active_format_controller_pak_message },
        { "修复旧式记忆卡序列号", active_repair_controller_pak_serial_message },
        { "删除单个存档项", active_single_note_delete_message },
        { "恢复完整记忆卡镜像", active_restore_controller_pak_message },
        { "恢复单个存档项镜像", active_restore_controller_pak_note_message },
        COMPONENT_CONTEXT_MENU_LIST_END,
    }
};

/* =========================
   存档项列表填充
   ========================= */

static void write_note_name_info_list(
    int16_t controller, int index, char *entry_name) {

    char filename_cpak[256];
    snprintf(filename_cpak, sizeof(filename_cpak),
             "%s%s",
             CPAK_MOUNT_ARRAY[controller],
             entry_name);

    int size =
        get_block_size_from_fs_path(filename_cpak);

    if (size < 0) {
        snprintf(
            controller_pak_name_notes_bank_size[index],
            sizeof(controller_pak_name_notes_bank_size[index]),
            " ");
    } else {
        snprintf(
            controller_pak_name_notes_bank_size[index],
            sizeof(controller_pak_name_notes_bank_size[index]),
            "(%-3.3d)", size);
    }

    snprintf(controller_pak_name_notes[index],
             MAX_STRING_LENGTH, "%s", entry_name);

    parse_cpakfs_fullname(
        entry_name, &cpakfs_path_strings[index]);
}

static void populate_list_cpakfs(void) {
    if (has_mem && !ctr_p_data_loop) {
        free_controller_pak_name_notes();

        if (dir_findfirst(
                CPAK_MOUNT_ARRAY[controller_selected],
                &dir_entry) >= 0) {

            write_note_name_info_list(
                controller_selected, 0, dir_entry.d_name);

            int i = 1;
            while (dir_findnext(
                       CPAK_MOUNT_ARRAY[controller_selected],
                       &dir_entry) == 0) {

                write_note_name_info_list(
                    controller_selected, i, dir_entry.d_name);

                i++;
                if (i >= MAX_NUM_NOTES) break;
            }
            ctr_p_data_loop = true;
        }
    }
}

/* =========================
   操作：完整记忆卡备份
   ========================= */

static void dump_complete_cpak(int port) {
    snprintf(failure_message_note,
             sizeof(failure_message_note), " ");

    int banks = cpak_probe_banks(port);
    if (banks < 1) {
        banks = 1;
    }

    get_rtc_time(string_datetime_cpak);

    char complete_filename[200];
    snprintf(complete_filename, sizeof(complete_filename),
             "%s/CPAK_%s%s",
             CPAK_PATH, string_datetime_cpak, CPAK_EXTENSION);

    FILE *fp = fopen(complete_filename, "wb");
    if (!fp) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "无法创建文件：%s",
                 complete_filename);
        error_message_displayed = true;
        return;
    }

    uint8_t *bankbuf = scratch_malloc(MEMPAK_BANK_SIZE);
    bool used_scratch = true;
    if (!bankbuf) {
        used_scratch = false;
        bankbuf = malloc(MEMPAK_BANK_SIZE);
    }
    if (!bankbuf) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "内存分配失败！");
        error_message_displayed = true;
        fclose(fp);
        return;
    }

    for (int b = 0; b < banks; ++b) {
        int rd = cpak_read((joypad_port_t)port, (uint8_t)b, 0, bankbuf, MEMPAK_BANK_SIZE);
        if (rd < 0 || rd != MEMPAK_BANK_SIZE) {
            snprintf(failure_message_note,
                     sizeof(failure_message_note),
                     "读取区块 %d 失败（错误码 %d）",
                     b, rd);
            error_message_displayed = true;
            if (used_scratch) {
                scratch_free(bankbuf);
            } else {
                free(bankbuf);
            }
            fclose(fp);
            return;
        }

        size_t wr = fwrite(bankbuf, 1, MEMPAK_BANK_SIZE, fp);
        if (wr != MEMPAK_BANK_SIZE) {
            snprintf(failure_message_note,
                     sizeof(failure_message_note),
                     "写入文件失败：%s",
                     complete_filename);
            error_message_displayed = true;
            if (used_scratch) {
                scratch_free(bankbuf);
            } else {
                free(bankbuf);
            }
            fclose(fp);
            return;
        }
    }

    if (used_scratch) {
        scratch_free(bankbuf);
    } else {
        free(bankbuf);
    }
    fclose(fp);
    process_complete_full_dump = true;
}

/* =========================
   操作：单个存档项备份
   ========================= */

static void dump_single_note(
    int _port, int16_t selected_index) {

    snprintf(failure_message_note,
             sizeof(failure_message_note), " ");

    char filename_note[256];
    snprintf(filename_note, sizeof(filename_note),
             "%s%s",
             CPAK_MOUNT_ARRAY[controller_selected],
             controller_pak_name_notes[selected_index]);

    FILE *fSource = fopen(filename_note, "rb");
    if (!fSource) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "控制器 %d 未找到存档项 %d！",
                 controller_selected + 1,
                 selected_index + 1);
        error_message_displayed = true;
        return;
    }

    get_rtc_time(string_datetime_cpak);

    char sanitized_note_name[MAX_STRING_LENGTH];
    cpakfs_sanitize_fat_filename(sanitized_note_name, controller_pak_name_notes[selected_index], sizeof(sanitized_note_name));
    snprintf(filename_note, sizeof(filename_note), "%s/%s_%s%s", CPAK_NOTES_PATH, sanitized_note_name, string_datetime_cpak, CPAK_NOTE_EXTENSION);


    FILE *fDump = fopen(filename_note, "wb");
    if (!fDump) {
        fclose(fSource);
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "无法创建存档项镜像：%s",
                 filename_note);
        error_message_displayed = true;
        return;
    }

    surface_t *d = display_try_get();
    rdpq_attach(d, NULL);
    ui_components_messagebox_draw(
        "正在备份存档项…\n\n存档项编号：N.%02d\n\n请勿关闭电源。",
        selected_index + 1
    );
    ui_components_loader_draw(
        0.0f, (char *)"正在保存手柄记忆卡存档项…");
    rdpq_detach_show();

    char buffer[4096];
    size_t bytes_read;

    while ((bytes_read =
            fread(buffer, 1, sizeof(buffer), fSource)) > 0) {

        size_t written =
            fwrite(buffer, 1, bytes_read, fDump);

        if (written < bytes_read) {
            fclose(fSource);
            fclose(fDump);
            snprintf(failure_message_note,
                     sizeof(failure_message_note),
                     "写入存档项镜像失败！");
            error_message_displayed = true;
            return;
        }
    }

    fclose(fSource);
    fclose(fDump);
    process_complete_note_dump = true;
}

/* =========================
   操作：删除单个存档项
   ========================= */

static void delete_single_note(
    int _port, unsigned short selected_index) {

    snprintf(failure_message_note,
             sizeof(failure_message_note), " ");

    char filename_note[256];
    snprintf(filename_note, sizeof(filename_note),
             "%s%s",
             CPAK_MOUNT_ARRAY[controller_selected],
             controller_pak_name_notes[selected_index]);

    if (!file_exists(filename_note)) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "控制器 %d 未找到存档项 %d！",
                 controller_selected + 1,
                 selected_index + 1);
        error_message_displayed = true;
        return;
    }

    remove(filename_note);

    if (file_exists(filename_note)) {
        snprintf(failure_message_note,
                 sizeof(failure_message_note),
                 "删除存档项失败：%s",
                 filename_note);
        error_message_displayed = true;
        return;
    }

    reset_vars();
    cpakfs_unmount(controller_selected);
    mounted[controller_selected] = false;
    has_pak[controller_selected] = false;
    corrupted[controller_selected] = false;
    unmounted = true;
    process_complete_delete = true;
}

/* =========================
   输入处理
   ========================= */

static bool is_one_of_process_complete(void) {
    return process_complete_full_dump ||
           process_complete_note_dump ||
           process_complete_format ||
           process_complete_delete ||
           process_complete_serial_repair ||
           error_message_displayed;
}

static void process(menu_t *menu) {
    if (is_one_of_process_complete()) {
        if (process_complete_full_dump &&
            menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            process_complete_full_dump = false;
            return;
        }
        if (process_complete_note_dump &&
            menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            process_complete_note_dump = false;
            return;
        }
        if (process_complete_format &&
            menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            process_complete_format = false;
            return;
        }
        if (process_complete_delete &&
            menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            process_complete_delete = false;
            return;
        }
        if (process_complete_serial_repair && menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            process_complete_serial_repair = false;
            return;
        }
        if (error_message_displayed &&
            menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            error_message_displayed = false;
            return;
        }
        return;
    }

    if (ui_components_context_menu_process(
            menu, &options_context_menu)) {
        return;
    }

    if (start_serial_repair) {
        return;
    }

    if (show_serial_repair_confirm_message) {
        if (menu->actions.enter) {
            sound_play_effect(SFX_ENTER);
            show_serial_repair_confirm_message = false;
            start_serial_repair = true;
        } else if (menu->actions.back) {
            sound_play_effect(SFX_EXIT);
            show_serial_repair_confirm_message = false;
        }
        return;
    }

    if (!show_complete_dump_confirm_message &&
        !show_complete_write_confirm_message &&
        !show_single_note_write_info_message &&
        !show_single_note_dump_confirm_message &&
        !show_single_note_delete_confirm_message &&
        !show_format_controller_pak_confirm_message &&
        !show_serial_repair_confirm_message) {

        if (menu->actions.go_left) {
            sound_play_effect(SFX_SETTING);
            controller_selected =
                ((controller_selected - 1) + 4) % 4;
            reset_vars();
        } else if (menu->actions.go_right) {
            sound_play_effect(SFX_SETTING);
            controller_selected =
                ((controller_selected + 1) + 4) % 4;
            reset_vars();
        } else if (menu->actions.back) {
            unmount_all_cpakfs();
            reset_vars();
            for (int i = 0; i < 4; i++) {
                mounted[i] = false;
                has_pak[i] = false;
                corrupted[i] = false;
                memset(&stats_per_port[i], 0,
                       sizeof(stats_per_port[i]));
            }
            sound_play_effect(SFX_EXIT);
            menu->next_mode = MENU_MODE_BROWSER;
            return;
        } else if (menu->actions.options &&
                   use_rtc && has_mem) {
            sound_play_effect(SFX_SETTING);
            ui_components_context_menu_show(
                &options_context_menu);
        }
    }

    check_accessories(controller_selected);
    populate_list_cpakfs();

    if (has_mem && !corrupted_pak) {
        if (menu->actions.enter &&
            use_rtc &&
            !show_complete_dump_confirm_message &&
            !show_complete_write_confirm_message &&
            !show_single_note_write_info_message &&
            !show_single_note_dump_confirm_message &&
            !show_single_note_delete_confirm_message &&
            !show_format_controller_pak_confirm_message &&
            !show_serial_repair_confirm_message) {

            sound_play_effect(SFX_ENTER);
            show_complete_dump_confirm_message = true;
            return;
        }

        if (menu->actions.lz_context &&
            use_rtc &&
            !show_complete_dump_confirm_message &&
            !show_complete_write_confirm_message &&
            !show_single_note_write_info_message &&
            !show_single_note_dump_confirm_message &&
            !show_single_note_delete_confirm_message &&
            !show_format_controller_pak_confirm_message &&
            !show_serial_repair_confirm_message) {

            sound_play_effect(SFX_ENTER);
            show_single_note_dump_confirm_message = true;
            return;
        }

        if (show_complete_dump_confirm_message) {
            if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_complete_dump_confirm_message = false;
                start_complete_dump = true;
            } else if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                show_complete_dump_confirm_message = false;
            }
            return;
        }

        if (show_single_note_dump_confirm_message) {
            if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_single_note_dump_confirm_message = false;
                start_single_note_dump = true;
            } else if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                show_single_note_dump_confirm_message = false;
            } else if (menu->actions.go_up) {
                sound_play_effect(SFX_CURSOR);
                index_selected = dec_index_note(index_selected);
            } else if (menu->actions.go_down) {
                sound_play_effect(SFX_CURSOR);
                index_selected = inc_index_note(index_selected);
            }
            return;
        }

        if (show_single_note_delete_confirm_message) {
            if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_single_note_delete_confirm_message = false;
                start_single_note_delete = true;
            } else if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                show_single_note_delete_confirm_message = false;
            } else if (menu->actions.go_left) {
                sound_play_effect(SFX_CURSOR);
                index_selected = dec_index_note(index_selected);
            } else if (menu->actions.go_right) {
                sound_play_effect(SFX_CURSOR);
                index_selected = inc_index_note(index_selected);
            }
            return;
        }

        if (show_format_controller_pak_confirm_message) {
            if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_format_controller_pak_confirm_message = false;
                start_format_controller_pak = true;
            } else if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                show_format_controller_pak_confirm_message = false;
            }
            return;
        }

    } else if (has_mem && corrupted_pak) {
        if (!show_format_controller_pak_confirm_message) {
            if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                menu->next_mode = MENU_MODE_BROWSER;
            } else if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_format_controller_pak_confirm_message = true;
            }
        } else {
            if (menu->actions.enter) {
                sound_play_effect(SFX_ENTER);
                show_format_controller_pak_confirm_message = false;
                start_format_controller_pak = true;
            } else if (menu->actions.back) {
                sound_play_effect(SFX_EXIT);
                show_format_controller_pak_confirm_message = false;
            }
        }
    }
}

/** 计算字符串显示宽度（全角×2，半角×1，忽略换行） */
static int calc_indent_spaces(const char *s) {
    int w = 0;
    while (*s) {
        if (*s == '\t') {
            /* \t 按制表位宽度算 */
            w += 32;
            s++;
        } else if ((unsigned char)*s >= 0x80) {
            int bytes = ((*s & 0xF0) == 0xF0) ? 4 :
                        ((*s & 0xE0) == 0xE0) ? 3 :
                        ((*s & 0xC0) == 0xC0) ? 2 : 1;
            s += bytes;
            w += 2;
        } else {
            if (*s != '\n' && *s != '\r') w += 1;
            s++;
        }
    }
    return w * 2;
}

/** 根据已格式化字符串生成空格缩进 */
static void make_indent(const char *formatted, char *buf, int buf_size) {
    int spaces = calc_indent_spaces(formatted) + 2;
    if (spaces > buf_size - 1) spaces = buf_size - 1;
    memset(buf, ' ', spaces);
    buf[spaces] = '\0';
}

/**
 * @brief 绘制主区域格式化文本（不换行，支持自定义制表位）
 *
 * 专门用于需要对齐多列的表格场景。wrap=WRAP_NONE 保证 \t 和空格不被折叠。
 * 制表位由调用方通过 tabstops 数组指定（像素值，0-terminated），
 * NULL 则使用 libdragon 默认（每32像素一个）。
 *
 * @param style    字体样式
 * @param align    水平对齐
 * @param valign   垂直对齐
 * @param tabstops 制表位像素数组（0-terminated），传 NULL 用默认值
 * @param fmt      格式化字符串
 * @param ...      可变参数
 */
void ui_components_main_text_draw_nowrap(
    menu_font_type_t style,
    rdpq_align_t align,
    rdpq_valign_t valign,
    const int16_t *tabstops,
    const char *fmt,
    ...
) {
    char buffer[1024];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, fmt, va);
    va_end(va);

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id    = style,
            .width       = VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
            .height      = LAYOUT_ACTIONS_SEPARATOR_Y - OVERSCAN_HEIGHT - (TEXT_MARGIN_VERTICAL * 2),
            .align       = align,
            .valign      = valign,
            .wrap        = WRAP_NONE,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
            .tabstops    = (int16_t *)tabstops,
        },
        FNT_DEFAULT,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL,
        formatted,
        nbytes
    );

    if (formatted != buffer) {
        free(formatted);
    }
}

/* =========================
   界面绘制
   ========================= */
static void draw(menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    char has_mem_text[64];
    char free_space_cpak_text[64];
    menu_font_type_t style = STL_DEFAULT;

    if (has_mem) {
        snprintf(has_mem_text, sizeof(has_mem_text),
                 "  %s", "       已检测到手柄记忆卡");
        style = STL_GREEN;

        if (!corrupted_pak) {
            snprintf(free_space_cpak_text,
                     sizeof(free_space_cpak_text),
                     "%d / 123 %s",
                     cpakfs_stats.pages.total -
                         cpakfs_stats.pages.used,
                     "空闲区块");
        } else {
            snprintf(has_mem_text, sizeof(has_mem_text),
                     "  %s", "       手柄记忆卡已损坏");
            style = STL_ORANGE;
            snprintf(free_space_cpak_text,
                     sizeof(free_space_cpak_text), " ");
        }
        if (!corrupted_pak && serial_repair_needed[controller_selected]) {
            snprintf(has_mem_text, sizeof(has_mem_text), "  %s",
                     generic_serial[controller_selected]
                         ? "       旧式序列号：按 R 修复"
                         : "       序列号副本不一致：按 R 修复");
            style = STL_ORANGE;
        }
    } else {
        snprintf(has_mem_text, sizeof(has_mem_text),
                 "  %s", "       未检测到手柄记忆卡");
        style = STL_ORANGE;
        snprintf(free_space_cpak_text,
                 sizeof(free_space_cpak_text), " ");
    }

    /* ---- 标题 ---- */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "手柄记忆卡管理器\n"
    );

    char str_line[64]={0};
    /* ---- 控制器行 ---- */
    snprintf(str_line, sizeof(str_line),
            "\n控制器：< %d >\n", controller_selected + 1);
    ui_components_main_text_draw(
        STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, str_line);

    char indent_spaces[64]={0};
    make_indent(str_line, indent_spaces, sizeof(indent_spaces));

    /* ---- 状态文本 ---- */
    ui_components_main_text_draw(
        style,
        ALIGN_LEFT, VALIGN_TOP,
        "\n%s%s\n",
        indent_spaces, has_mem_text
    );

    if (has_mem && !corrupted_pak) {
        /* ---- 空闲区块 ---- */
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n%s\n",
            free_space_cpak_text
        );

        /* ---- ★ 4列一次画完，\t 对齐，WRAP_NONE ---- */
        static const int16_t cpak_tabstops[] = {
            220,   /* gamecode 列起始（第一列宽 ~220px） */
            300,   /* ext 列起始 */
            360,   /* size 列起始 */
            0      /* 0-terminated，必须 */
        };

        /* ---- 列头 ---- */
        snprintf(str_line, sizeof(str_line), "N.01: " );
        make_indent(str_line, indent_spaces, sizeof(indent_spaces));
        ui_components_main_text_draw_nowrap(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,cpak_tabstops,
            "\n\n\n"
            "%s%s\t%s\t%s\t%s\n",
            indent_spaces,
            "名称",
            "代码",
            "扩展",
            "大小[区块]"
        );

        ui_components_main_text_draw_nowrap(
            style, ALIGN_LEFT, VALIGN_TOP, cpak_tabstops,
            "\n\n\n\n"
            "N.01: %s\t%s\t%s\t%s\n"
            "N.02: %s\t%s\t%s\t%s\n"
            "N.03: %s\t%s\t%s\t%s\n"
            "N.04: %s\t%s\t%s\t%s\n"
            "N.05: %s\t%s\t%s\t%s\n"
            "N.06: %s\t%s\t%s\t%s\n"
            "N.07: %s\t%s\t%s\t%s\n"
            "N.08: %s\t%s\t%s\t%s\n"
            "N.09: %s\t%s\t%s\t%s\n"
            "N.10: %s\t%s\t%s\t%s\n"
            "N.11: %s\t%s\t%s\t%s\n"
            "N.12: %s\t%s\t%s\t%s\n"
            "N.13: %s\t%s\t%s\t%s\n"
            "N.14: %s\t%s\t%s\t%s\n"
            "N.15: %s\t%s\t%s\t%s\n"
            "N.16: %s\t%s\t%s\t%s\n",
            /* 行01 */
            cpakfs_path_strings[0].filename,
            cpakfs_path_strings[0].gamecode,
            cpakfs_path_strings[0].ext,
            controller_pak_name_notes_bank_size[0],
            /* 行02 */
            cpakfs_path_strings[1].filename,
            cpakfs_path_strings[1].gamecode,
            cpakfs_path_strings[1].ext,
            controller_pak_name_notes_bank_size[1],
            /* 行03 */
            cpakfs_path_strings[2].filename,
            cpakfs_path_strings[2].gamecode,
            cpakfs_path_strings[2].ext,
            controller_pak_name_notes_bank_size[2],
            /* 行04 */
            cpakfs_path_strings[3].filename,
            cpakfs_path_strings[3].gamecode,
            cpakfs_path_strings[3].ext,
            controller_pak_name_notes_bank_size[3],
            /* 行05 */
            cpakfs_path_strings[4].filename,
            cpakfs_path_strings[4].gamecode,
            cpakfs_path_strings[4].ext,
            controller_pak_name_notes_bank_size[4],
            /* 行06 */
            cpakfs_path_strings[5].filename,
            cpakfs_path_strings[5].gamecode,
            cpakfs_path_strings[5].ext,
            controller_pak_name_notes_bank_size[5],
            /* 行07 */
            cpakfs_path_strings[6].filename,
            cpakfs_path_strings[6].gamecode,
            cpakfs_path_strings[6].ext,
            controller_pak_name_notes_bank_size[6],
            /* 行08 */
            cpakfs_path_strings[7].filename,
            cpakfs_path_strings[7].gamecode,
            cpakfs_path_strings[7].ext,
            controller_pak_name_notes_bank_size[7],
            /* 行09 */
            cpakfs_path_strings[8].filename,
            cpakfs_path_strings[8].gamecode,
            cpakfs_path_strings[8].ext,
            controller_pak_name_notes_bank_size[8],
            /* 行10 */
            cpakfs_path_strings[9].filename,
            cpakfs_path_strings[9].gamecode,
            cpakfs_path_strings[9].ext,
            controller_pak_name_notes_bank_size[9],
            /* 行11 */
            cpakfs_path_strings[10].filename,
            cpakfs_path_strings[10].gamecode,
            cpakfs_path_strings[10].ext,
            controller_pak_name_notes_bank_size[10],
            /* 行12 */
            cpakfs_path_strings[11].filename,
            cpakfs_path_strings[11].gamecode,
            cpakfs_path_strings[11].ext,
            controller_pak_name_notes_bank_size[11],
            /* 行13 */
            cpakfs_path_strings[12].filename,
            cpakfs_path_strings[12].gamecode,
            cpakfs_path_strings[12].ext,
            controller_pak_name_notes_bank_size[12],
            /* 行14 */
            cpakfs_path_strings[13].filename,
            cpakfs_path_strings[13].gamecode,
            cpakfs_path_strings[13].ext,
            controller_pak_name_notes_bank_size[13],
            /* 行15 */
            cpakfs_path_strings[14].filename,
            cpakfs_path_strings[14].gamecode,
            cpakfs_path_strings[14].ext,
            controller_pak_name_notes_bank_size[14],
            /* 行16 */
            cpakfs_path_strings[15].filename,
            cpakfs_path_strings[15].gamecode,
            cpakfs_path_strings[15].ext,
            controller_pak_name_notes_bank_size[15]
        );
    }

    /* ---- 上下文菜单 ---- */
    ui_components_context_menu_draw(&options_context_menu);

    style = (has_mem && !corrupted_pak)
                ? STL_DEFAULT
                : STL_GRAY;

    if (!use_rtc) {
        ui_components_main_text_draw(
            STL_ORANGE,
            ALIGN_LEFT, VALIGN_TOP,
            "%s",
            "未启用 RTC\n"
        );
        style = STL_GRAY;
    }

    if (!corrupted_pak) {
        ui_components_actions_bar_text_draw(
            style,
            ALIGN_LEFT, VALIGN_TOP,
            "%s%s",
            "A：备份整个记忆卡\n",
            "B：返回\n"
        );
        ui_components_actions_bar_text_draw(
            style,
            ALIGN_RIGHT, VALIGN_TOP,
            "%s%s",
            "L｜Z：备份单个存档项\n",
            "R：选项\n"
        );
    } else {
        ui_components_actions_bar_text_draw(
            style,
            ALIGN_LEFT, VALIGN_TOP,
            "%s\n"
            "\n",
            "A：格式化手柄记忆卡\n"
        );
    }

    ui_components_actions_bar_text_draw(
        style,
        ALIGN_CENTER, VALIGN_TOP,
        "\n◀ 切换控制器 ▶\n"
    );

    /* ---- 消息框 ---- */
    if (error_message_displayed) {
        ui_components_messagebox_draw(
            "%s：%s\n\n%s",
            "错误", failure_message_note,
            "按 A 继续。"
        );
    }

    if (process_complete_format) {
        ui_components_messagebox_draw(
            "%s\n\n%s",
            "手柄记忆卡已格式化。\n\n",
            "按 A 继续。"
        );
    }

    if (process_complete_full_dump) {
        ui_components_messagebox_draw(
            "%s\n%s\n\n%s",
            "记忆卡已保存至：\n", CPAK_PATH,
            "按 A 继续。"
        );
    }

    if (process_complete_note_dump) {
        ui_components_messagebox_draw(
            "%s\n%s/notes\n\n%s",
            "存档项已保存至：\n", CPAK_PATH,
            "按 A 继续。"
        );
    }

    if (process_complete_delete) {
        ui_components_messagebox_draw(
            "%s %d %s\n\n%s",
            "存档项", index_selected + 1,
            "已从手柄记忆卡删除。",
            "按 A 继续。"
        );
    }

    if (process_complete_serial_repair) {
        ui_components_messagebox_draw(
            "手柄记忆卡序列号已修复。\n\n"
            "按 A 继续。"
        );
    }

    if (show_serial_repair_confirm_message) {
        ui_components_messagebox_draw(
            "该手柄记忆卡的序列号需要修复。\n"
            "修复不会更改存档数据。\n\n"
            "A：确认    B：取消"
        );
    }

    if (show_complete_dump_confirm_message &&
        !start_complete_dump) {
        ui_components_messagebox_draw(
            "%s\n\n%s    %s",
            "是否备份当前手柄记忆卡？\n\n",
            "A：确认", "B：取消"
        );
    }

    if (show_single_note_dump_confirm_message &&
        !start_single_note_dump) {
        ui_components_messagebox_draw(
            "%s\n\n%s：N.%02d\n\n%s    %s\n%s",
            "选择要备份的存档项：\n\n",
            "当前存档项", index_selected + 1,
            "A：确认", "B：取消",
            "▼▲：切换存档项"
        );
    }

    if (show_single_note_delete_confirm_message &&
        !start_single_note_delete) {
        ui_components_messagebox_draw(
            "%s\n\n%s：N.%02d\n\n%s    %s\n%s",
            "选择要删除的存档项：\n\n",
            "当前存档项", index_selected + 1,
            "A：确认", "B：取消",
            "◀▶：切换存档项"
        );
    }

    if (show_format_controller_pak_confirm_message &&
        !start_format_controller_pak) {
        ui_components_messagebox_draw(
            "%s\n\n%s    %s",
            "是否格式化手柄记忆卡？\n\n",
            "A：确认", "B：取消"
        );
    }

    if (show_complete_write_confirm_message) {
        ui_components_messagebox_draw(
            "%s%s\n\n%s",
            "要恢复完整记忆卡镜像，请选择扩展名为\n",
            "\".mpk\" 或 \".pak\" 的文件。\n\n",
            "B：返回\n"
        );
    }

    if (show_single_note_write_info_message) {
        ui_components_messagebox_draw(
            "%s%s\n\n%s",
            "要恢复单个存档项，请选择扩展名为\n",
            "\".mpkn\" 或 \".paknote\" 的文件。\n\n",
            "B：返回\n"
        );
    }

    /* 执行实际操作 */
    if (start_complete_dump) {
        if (cpakfs_stats.pages.used <= 0) {
            rdpq_detach_show();
            snprintf(failure_message_note,
                     sizeof(failure_message_note),
                     "控制器 %d 的记忆卡中没有数据！",
                     controller_selected + 1);
            error_message_displayed = true;
            start_complete_dump = false;
            return;
        }

        ui_components_loader_draw(
            0.0f, "正在保存手柄记忆卡…");
        rdpq_detach_show();
        dump_complete_cpak(controller_selected);
        start_complete_dump = false;
        return;
    }

    if (start_single_note_dump) {
        rdpq_detach_show();
        dump_single_note(controller_selected, index_selected);
        start_single_note_dump = false;
        return;
    }

    if (start_single_note_delete) {
        rdpq_detach_show();
        delete_single_note(controller_selected, index_selected);
        start_single_note_delete = false;
        return;
    }

    if (start_format_controller_pak) {
        rdpq_detach_show();
        format_controller_pak();
        start_format_controller_pak = false;
        return;
    }

    if (start_serial_repair) {
        rdpq_detach_show();
        uint8_t serial[CPAKFS_SERIAL_SIZE];
        cpakfs_unmount(controller_selected);
        if (!cpakfs_ensure_unique_serial(controller_selected, serial)) {
            snprintf(failure_message_note, sizeof(failure_message_note),
                     "无法修复手柄记忆卡序列号。");
            error_message_displayed = true;
        } else {
            generic_serial[controller_selected] = false;
            serial_repair_needed[controller_selected] = false;
            serial_checked[controller_selected] = true;
            process_complete_serial_repair = true;
        }
        mounted[controller_selected] = false;
        has_pak[controller_selected] = false;
        corrupted[controller_selected] = false;
        ctr_p_data_loop = false;
        start_serial_repair = false;
        return;
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_controller_pakfs_init(menu_t *menu) {
    ctr_p_data_loop = false;
    controller_selected = 0;
    reset_vars();
    unmount_all_cpakfs();
    unmounted = true;

    for (int i = 0; i < 4; i++) {
        mounted[i] = false;
        has_pak[i] = false;
        corrupted[i] = false;
        generic_serial[i] = false;
        serial_repair_needed[i] = false;
        serial_checked[i] = false;
        memset(&stats_per_port[i], 0,
               sizeof(stats_per_port[i]));
    }

    use_rtc = (menu->current_time >= 0);

    directory_create(CPAK_PATH);
    directory_create(CPAK_NOTES_PATH);

    ui_components_context_menu_init(&options_context_menu);
}

void view_controller_pakfs_display (menu_t *menu, surface_t *display) {
    process(menu);
    draw(menu, display);
}
