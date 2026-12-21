/**
 * @file view_controller_pak_dump_info.c
 * @brief 手柄记忆卡 存档恢复界面
 */

#include <stdbool.h>
#include <stdio.h>
#include <libdragon.h>

#include "views.h"
#include "../sound.h"
#include "../fonts.h"
#include "utils/cpakfs_utils.h"

/* =========================
   常量与全局状态
   ========================= */

/** @brief 手柄记忆卡单区块大小（32 KB） */
#define CONTROLLERPAK_BANK_SIZE 32768

/** @brief 当前选中的控制器端口（0–3） */
static int16_t controller_selected = 0;

/** @brief 手柄记忆卡镜像文件路径 */
static char cpak_path[255];

/** @brief 错误信息或状态提示 */
static char failure_message[255];

/** @brief 是否开始执行恢复操作 */
static bool start_complete_restore = false;

/* =========================
   手柄记忆卡恢复逻辑
   ========================= */

/**
 * @brief 将手柄记忆卡镜像恢复到实体控制器
 *
 * @param controller 控制器端口号（0–3）
 * @return true 成功，false 失败
 */
static bool restore_controller_pak(int controller) {
    snprintf(failure_message, sizeof(failure_message), " ");

    /* 检查手柄记忆卡是否存在 */
    if (!has_cpak(controller)) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "端口 %d 未检测到手柄记忆卡",
                 controller + 1);
        return false;
    }

    /* 卸载虚拟文件系统（如果存在） */
    cpakfs_unmount(controller);

    /* 分配区块缓冲区 */
    uint8_t *data = malloc(CONTROLLERPAK_BANK_SIZE);
    if (!data) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "内存分配失败");
        return false;
    }

    /* 打开镜像文件 */
    FILE *fp = fopen(cpak_path, "rb");
    if (!fp) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "无法打开记忆卡镜像文件");
        free(data);
        return false;
    }

    /* 获取文件大小 */
    if (fseek(fp, 0, SEEK_END) != 0) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "文件定位失败");
        fclose(fp);
        free(data);
        return false;
    }

    long filesize = ftell(fp);
    if (filesize < 0) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "无法获取文件大小");
        fclose(fp);
        free(data);
        return false;
    }

    rewind(fp);

    /* 计算所需区块数量 */
    int total_banks =
        (int)((filesize + CONTROLLERPAK_BANK_SIZE - 1) /
              CONTROLLERPAK_BANK_SIZE);

    /* 探测手柄记忆卡实际区块数量 */
    int banks_on_device = cpak_probe_banks(controller);
    if (banks_on_device < 1) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "检测记忆卡存储区块失败（%d）",
                 banks_on_device);
        fclose(fp);
        free(data);
        return false;
    }

    /* 检查容量是否足够 */
    if (total_banks > banks_on_device) {
        snprintf(failure_message,
                 sizeof(failure_message),
                 "镜像太大：需要 %d 个区块，但记忆卡只有 %d 个区块",
                 total_banks, banks_on_device);
        fclose(fp);
        free(data);
        return false;
    }

    debugf("正在恢复手柄记忆卡：%ld 字节（%d 区块）\n",
           filesize, total_banks);

    /* 逐区块写入 */
    for (int bank = 0; bank < total_banks; bank++) {
        size_t bytes_read =
            fread(data, 1, CONTROLLERPAK_BANK_SIZE, fp);

        if (bytes_read == 0 && ferror(fp)) {
            snprintf(failure_message,
                     sizeof(failure_message),
                     "读取镜像文件失败");
            fclose(fp);
            free(data);
            return false;
        }

        if (bytes_read == 0 && feof(fp)) {
            break; /* 空尾部（理论上不会发生） */
        }

        int written = cpak_write(
            (joypad_port_t)controller,
            (uint8_t)bank,
            0,
            data,
            bytes_read
        );

        if (written < 0) {
            snprintf(failure_message,
                     sizeof(failure_message),
                     "写入记忆卡失败（区块 %d，错误 %d）",
                     bank, written);
            fclose(fp);
            free(data);
            return false;
        }

        if ((size_t)written != bytes_read) {
            snprintf(failure_message,
                     sizeof(failure_message),
                     "写入记忆卡不完整（区块 %d：已写入 %d / %d 字节）",
                     bank, written, bytes_read);
            fclose(fp);
            free(data);
            return false;
        }
    }

    fclose(fp);
    free(data);

    snprintf(failure_message,
             sizeof(failure_message),
             "已恢复到端口 %d 的手柄记忆卡",
             controller + 1);

    return true;
}

/* =========================
   输入处理
   ========================= */

static void process (menu_t *menu) {
    if (menu->actions.go_left) {
        sound_play_effect(SFX_CURSOR);
        controller_selected = ((controller_selected - 1) + 4) % 4;
    } else if (menu->actions.go_right) {
        sound_play_effect(SFX_CURSOR);
        controller_selected = ((controller_selected + 1) + 4) % 4;
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.enter) {
        sound_play_effect(SFX_ENTER);
        start_complete_restore = true;
    }
}

/* =========================
   界面绘制
   ========================= */

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
    ui_components_layout_draw();

    /* 标题 */
    ui_components_main_text_draw(
        STL_DEFAULT,
        ALIGN_CENTER, VALIGN_TOP,
        "%s\n",
        "恢复手柄记忆卡存档"
    );

    /* 镜像路径 */
    ui_components_main_text_draw(
        STL_GREEN,
        ALIGN_CENTER, VALIGN_TOP,
        "\n"
        "%s\n"
        "\n"
        "\n",
        cpak_path
    );

    /* 状态 / 错误信息 */
    ui_components_main_text_draw(
        STL_ORANGE,
        ALIGN_CENTER, VALIGN_TOP,
        "\n"
        "\n"
        "\n"
        "%s\n",
        failure_message
    );

    /* 确认对话框 */
    ui_components_messagebox_draw(
        "将存档恢复到端口 %d 的手柄记忆卡？\n\nA: 是    B: 否",
        controller_selected + 1
    );

    /* 执行恢复 */
    if (start_complete_restore) {
        ui_components_loader_draw(
            0.0f, "正在写入手柄记忆卡...");
        rdpq_detach_show();

        if (restore_controller_pak(controller_selected) &&
            failure_message[0] == ' ') {
            menu->next_mode = MENU_MODE_BROWSER;
        }

        start_complete_restore = false;
        return;
    }

    rdpq_detach_show();
}

/* =========================
   视图生命周期
   ========================= */

void view_controller_pak_dump_info_init (menu_t *menu) {
    path_t *path = path_clone_push(
        menu->browser.directory,
        menu->browser.entry->name
    );

    snprintf(cpak_path, sizeof(cpak_path), "%s", path_get(path));
    start_complete_restore = false;
    snprintf(failure_message, sizeof(failure_message), " ");

    path_free(path);
}

void view_controller_pak_dump_info_display (
    menu_t *menu, surface_t *display) {

    process(menu);
    draw(menu, display);
}