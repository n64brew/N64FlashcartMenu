/**
 * @file boxart.c
 * @brief 封面图（Boxart）UI 组件实现
 * @ingroup ui_components
 */

#include <stdlib.h>

#include "../ui_components.h"
#include "../path.h"
#include "../png_decoder.h"
#include "constants.h"
#include "utils/fs.h"

/* =========================
   路径常量
   ========================= */

/** @brief 旧版封面目录（兼容模式） */
#define OLD_BOXART_DIRECTORY     "menu/boxart"

/** @brief 新版元数据封面目录 */
#define METADATA_BASE_DIRECTORY  "menu/metadata"

/** @brief Homebrew ROM 封面子目录 */
#define HOMEBREW_ID_SUBDIRECTORY "homebrew"

/* =========================
   PNG 解码回调
   ========================= */

/**
 * @brief PNG 解码完成后的回调函数
 *
 * 当 PNG 解码完成时，由解码器调用此函数。
 *
 * @param err 解码错误码
 * @param decoded_image 解码后的图像表面
 * @param callback_data 指向 boxart 组件的指针
 */
static void png_decoder_callback(
    png_err_t err,
    surface_t *decoded_image,
    void *callback_data) {

    component_boxart_t *b =
        (component_boxart_t *)callback_data;

    b->image = decoded_image;
    if(err == PNG_OK)
    {
        b->state = BOXART_STATE_COMPLETED;
    }
    else if(err == PNG_ERR_ABORTED)
    {
        b->state = BOXART_STATE_ABORTED;//中断
    }
    else
    {
        b->state = BOXART_STATE_FAILED;
    }
}

/* =========================
   封面初始化
   ========================= */

/**
 * @brief 初始化并加载指定游戏的封面图
 *
 * 根据游戏代码或 ROM 标题查找封面文件，
 * 并启动异步 PNG 解码。
 *
 * @param storage_prefix 存储前缀（如 SD 卡根目录）
 * @param game_code 4 字节游戏代码
 * @param rom_title ROM 标题（可为 NULL）
 * @param current_image_view 当前封面视角（正面 / 背面 / 侧面等）
 * @return 封面组件指针，失败返回 NULL
 */
component_boxart_t *ui_components_boxart_init(
    const char *storage_prefix,
    const char *game_code,
    const char *rom_title,
    file_image_type_t current_image_view) {

    char boxart_path[32];
    path_t *path = NULL;

    // ------------------------------
    // 1. 构建基础目录（metadata 或旧版 boxart）
    // ------------------------------
    path = path_init(storage_prefix, METADATA_BASE_DIRECTORY);

    /* Homebrew ROM 使用标题作为目录名 */
    if (game_code[1] == 'E' && game_code[2] == 'D') {
        char safe_title[21];
        memcpy(safe_title, rom_title, 20);
        safe_title[20] = '\0';

        snprintf(boxart_path, sizeof(boxart_path),
                 HOMEBREW_ID_SUBDIRECTORY "/%s", safe_title);
        path_push(path, boxart_path);
    }
    /* 商业 ROM 使用游戏代码目录 */
    else {
        snprintf(boxart_path, sizeof(boxart_path),
                 "%c/%c/%c/%c",
                 game_code[0], game_code[1],
                 game_code[2], game_code[3]);
        path_push(path, boxart_path);

        /* 如果带地区码的目录不存在，则回退 */
        if (!directory_exists(path_get(path))) {
            path_pop(path);
        }

        /* 如果 metadata 目录也不存在，回退到旧版 boxart 目录 */
        if (!directory_exists(path_get(path))) {
            path_free(path);
            path = path_init(storage_prefix, OLD_BOXART_DIRECTORY);
            path_push(path, boxart_path);

            if (!directory_exists(path_get(path))) {
                path_pop(path);
            }
        }
    }

    debugf("封面：使用路径 %s\n", boxart_path);

    // ------------------------------
    // 2. 拼接最终封面文件名
    // ------------------------------
    if (directory_exists(path_get(path))) {
        switch (current_image_view) {
            case IMAGE_GAMEPAK_FRONT:
                path_push(path, "gamepak_front.png");
                break;
            case IMAGE_GAMEPAK_BACK:
                path_push(path, "gamepak_back.png");
                break;
            case IMAGE_BOXART_BACK:
                path_push(path, "boxart_back.png");
                break;
            case IMAGE_BOXART_LEFT:
                path_push(path, "boxart_left.png");
                break;
            case IMAGE_BOXART_RIGHT:
                path_push(path, "boxart_right.png");
                break;
            case IMAGE_BOXART_BOTTOM:
                path_push(path, "boxart_bottom.png");
                break;
            case IMAGE_BOXART_TOP:
                path_push(path, "boxart_top.png");
                break;
            default:
                path_push(path, "boxart_front.png");
                break;
        }
    }

    // ================================
    // ⭐ 关键修改：先判断文件是否存在
    // ================================
    if (!file_exists(path_get(path))) {
        path_free(path);
        return NULL; // ❌ 不存在 → 直接返回，不创建对象
    }

    // ================================
    // ✅ 文件存在 → 才创建封面对象
    // ================================
    component_boxart_t *b;
    if ((b = calloc(1, sizeof(component_boxart_t))) == NULL) {
        path_free(path);
        return NULL;
    }

    b->state = BOXART_STATE_LOADING;
    png_err_t err = png_decoder_start(
            path_get(path),
            BOXART_WIDTH_MAX,
            BOXART_HEIGHT_MAX,
            png_decoder_callback,
            b);
    // ------------------------------
    // 3. 启动异步加载
    // ------------------------------
    if (err == PNG_OK) 
    {
        path_free(path);
        return b;
    }

    // ------------------------------
    // 4. 失败清理
    // ------------------------------
    b->state = BOXART_STATE_FAILED;//都认为解码失败
    path_free(path);
    free(b);
    return NULL;
}

/* =========================
   资源释放
   ========================= */

/**
 * @brief 释放封面组件及其资源
 *
 * @param b 封面组件指针
 */
void ui_components_boxart_free(component_boxart_t *b) {
    if (b) 
    {
        if (b->state == BOXART_STATE_LOADING) 
        {
            png_decoder_abort();
        }
        if (b->image) 
        {
            surface_free(b->image);
            free(b->image);
            b->image = NULL;
        }
        b->state = BOXART_STATE_IDLE;
        free(b);
    }
}

/* =========================
   绘制封面
   ========================= */

/**
 * @brief 绘制封面图或加载占位框
 *
 * @param b        封面组件指针
 * @param opt_x    可选 X 坐标（传 -1 则使用默认 BOXART_X）
 * @param opt_y    可选 Y 坐标（传 -1 则使用默认 BOXART_Y）
 */
void ui_components_boxart_draw(component_boxart_t *b, int opt_x, int opt_y) 
{
    // 如果传 -1，就用默认坐标；否则用外部传入的坐标
    int box_x = (opt_x == -1) ? BOXART_X : opt_x;
    int box_y = (opt_y == -1) ? BOXART_Y : opt_y;

    if (b && b->image &&
        b->image->width <= BOXART_WIDTH_MAX &&
        b->image->height <= BOXART_HEIGHT_MAX)
    {
        rdpq_mode_push();
        rdpq_set_mode_copy(false);

        // 日本版封面（不使用外部坐标，保持原有定位）
        if (b->image->height == BOXART_HEIGHT_MAX) {
            box_x = BOXART_X_JP;
            box_y = BOXART_Y_JP;
        }
        // 64DD 封面（不使用外部坐标，保持原有定位）
        else if (b->image->width == BOXART_WIDTH_DD &&
                 b->image->height == BOXART_HEIGHT_DD) {
            box_x = BOXART_X_DD;
            box_y = BOXART_Y_DD;
        }

        rdpq_tex_blit(b->image, box_x, box_y, NULL);
        rdpq_mode_pop();
    }
    else {
        // 占位框也使用最终确定的 box_x / box_y
        ui_components_box_draw(
            box_x,
            box_y,
            box_x + BOXART_WIDTH,
            box_y + BOXART_HEIGHT,
            BOXART_LOADING_COLOR
        );
    }
}

/**
 * @brief 绘制封面图：按宽度等比缩放，X轴居中且Y轴以底边为基准对齐。
 * 
 * @details 该函数强制将图像宽度缩放至 BOXART_WIDTH_MAX。
 *          利用 RDPQ 的 cx/cy 变换原点特性，将 (center_x, opt_y) 作为缩放后图像的【底部中心点】。
 *          X 轴自然水平居中；Y 轴则以该底边中心点为基准向上延伸。
 * 
 * @note    ⚠️ 警告：由于是按宽度强制拉伸，如果原图极高极窄，缩放后的图像可能会超出屏幕上边界。
 *          请确保底层 rdpq_tex_blit 具备硬件级视口裁剪能力。
 * 
 * @param b         指向 component_boxart_t 结构体的指针，包含待绘制的图像数据。
 *                  若为 NULL 或内部 image 为空，函数将安全返回。
 * @param center_x  目标绘制区域在水平方向上的绝对中心点 X 坐标。
 * @param opt_y     目标绘制区域在垂直方向上的底边 Y 坐标（传 -1 使用默认值 BOXART_Y）。
 */
void ui_components_boxart_draw_bottom_center(
    component_boxart_t *b,
    int center_x,
    int opt_y)
{
    if (!b || !b->image)
        return;

    const surface_t *img = b->image;
    const int max_w = BOXART_WIDTH_MAX;

    if (img->width <= 0 || img->height <= 0)
        return;

    /* 1️⃣ 计算等比缩放（仅按宽度） */
    float scale = (float)max_w / img->width;

    /* 2️⃣ 安全钳位（防止异常放大） */
    if (scale <= 0.0f || scale > 4.0f)
        scale = 1.0f;

    /* 3️⃣ 最终绘制 Y（默认兜底） */
    int draw_y = (opt_y == -1) ? BOXART_Y : opt_y;

    /* 4️⃣ 锚点：底部中心 */
    rdpq_blitparms_t parms = {
        .scale_x = scale,
        .scale_y = scale,
        .cx      = img->width  / 2.0f,
        .cy      = img->height,     // 底边
        .filtering = true           // ✅ 强烈建议开启
    };

    // 5. 执行硬件绘制
    rdpq_mode_push();             // 保存当前渲染状态
    rdpq_set_mode_copy(false);    // 设置为拷贝模式
    rdpq_tex_blit(b->image, center_x, draw_y, &parms); // 提交纹理绘制指令
    rdpq_mode_pop();              // 恢复渲染状态
}