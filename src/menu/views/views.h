/**
 * @file views.h
 * @brief 所有菜单视图模块及其渲染、初始化函数声明
 * @ingroup menu
 *
 * 该头文件声明了菜单系统中所有视图的初始化与画面绘制接口函数。
 */

#ifndef VIEWS_H__
#define VIEWS_H__

#include "../ui_components.h"
#include "../menu_state.h"
#include "../text_utils.h"
#include <libcart/cart.h>

/** @brief 格式化烧录卡类型 */
const char *format_cart_type(void);

/**
 * @addtogroup view
 * @{
 * @brief 菜单视图模块及对应接口函数
 */

/**
 * @brief 初始化启动界面
 *
 * @param menu 菜单主结构体指针
 */
void view_startup_init(menu_t *menu);

/**
 * @brief 绘制启动界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_startup_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化文件浏览界面
 *
 * @param menu 菜单主结构体指针
 */
void view_browser_init(menu_t *menu);

/**
 * @brief 绘制文件浏览界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_browser_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化文件信息界面
 *
 * @param menu 菜单主结构体指针
 */
void view_file_info_init(menu_t *menu);

/**
 * @brief 绘制文件信息界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_file_info_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化系统信息界面
 *
 * @param menu 菜单主结构体指针
 */
void view_system_info_init(menu_t *menu);

/**
 * @brief 绘制系统信息界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_system_info_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化图片查看界面
 *
 * @param menu 菜单主结构体指针
 */
void view_image_viewer_init(menu_t *menu);

/**
 * @brief 绘制图片查看界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_image_viewer_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化文本查看界面
 *
 * @param menu 菜单主结构体指针
 */
void view_text_viewer_init(menu_t *menu);

/**
 * @brief 绘制文本查看界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_text_viewer_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化音乐播放界面
 *
 * @param menu 菜单主结构体指针
 */
void view_music_player_init(menu_t *menu);

/**
 * @brief 绘制音乐播放界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_music_player_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化视频播放界面
 *
 * @param menu 菜单主结构体指针
 */
void view_video_player_init(menu_t *menu);

/**
 * @brief 绘制视频播放界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_video_player_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化关于/致谢界面
 *
 * @param menu 菜单主结构体指针
 */
void view_credits_init(menu_t *menu);

/**
 * @brief 绘制关于/致谢界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_credits_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化设置界面
 *
 * @param menu 菜单主结构体指针
 */
void view_settings_init(menu_t *menu);

/**
 * @brief 绘制设置界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_settings_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化时钟设置界面
 *
 * @param menu 菜单主结构体指针
 */
void view_rtc_init(menu_t *menu);

/**
 * @brief 绘制时钟设置界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_rtc_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化手柄记忆卡文件管理界面
 * @param menu 菜单主结构体指针
 */
void view_controller_pakfs_init(menu_t *menu);
/**
 * @brief 绘制手柄记忆卡文件管理界面
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_controller_pakfs_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化记忆卡备份信息界面
 * @param menu 菜单主结构体指针
 */
void view_controller_pak_dump_info_init(menu_t *menu);
/**
 * @brief 绘制记忆卡备份信息界面
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_controller_pak_dump_info_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化记忆卡笔记备份信息界面
 * @param menu 菜单主结构体指针
 */
void view_controller_pak_note_dump_info_init(menu_t *menu);
/**
 * @brief 绘制记忆卡笔记备份信息界面
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_controller_pak_note_dump_info_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化烧录卡信息界面
 *
 * @param menu 菜单主结构体指针
 */
void view_flashcart_info_init(menu_t *menu);

/**
 * @brief 绘制烧录卡信息界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_flashcart_info_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化ROM加载界面
 *
 * @param menu 菜单主结构体指针
 */
void view_load_rom_init(menu_t *menu);

/**
 * @brief 绘制ROM加载界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_load_rom_display(menu_t *menu, surface_t *display);

/** 初始化 ROM 补丁加载界面。 */
void view_load_rom_patch_init(menu_t *menu);

/** 绘制 ROM 补丁加载界面。 */
void view_load_rom_patch_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化光盘镜像加载界面
 *
 * @param menu 菜单主结构体指针
 */
void view_load_disk_init(menu_t *menu);

/**
 * @brief 绘制光盘镜像加载界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_load_disk_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化模拟器加载界面
 *
 * @param menu 菜单主结构体指针
 */
void view_load_emulator_init(menu_t *menu);

/**
 * @brief 绘制模拟器加载界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_load_emulator_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化通用错误提示界面
 *
 * @param menu 菜单主结构体指针
 */
void view_error_init(menu_t *menu);

/**
 * @brief 绘制通用错误提示界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_error_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化严重故障界面
 *
 * @param menu 菜单主结构体指针
 */
void view_fault_init(menu_t *menu);

/**
 * @brief 绘制严重故障界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_fault_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化收藏列表界面
 *
 * @param menu 菜单主结构体指针
 */
void view_favorite_init(menu_t *menu);

/**
 * @brief 绘制收藏列表界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_favorite_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化历史记录界面
 *
 * @param menu 菜单主结构体指针
 */
void view_history_init(menu_t *menu);

/**
 * @brief 绘制历史记录界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_history_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化金手指编辑界面
 *
 * @param menu 菜单主结构体指针
 */
void view_datel_code_editor_init(menu_t *menu);

/**
 * @brief 绘制金手指编辑界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_datel_code_editor_display(menu_t *menu, surface_t *display);

/**
 * @brief 初始化压缩包解压界面
 *
 * @param menu 菜单主结构体指针
 */
void view_extract_file_init(menu_t *menu);

/**
 * @brief 绘制压缩包解压界面
 *
 * @param menu 菜单主结构体指针
 * @param display 画面缓冲区指针
 */
void view_extract_file_display(menu_t *menu, surface_t *display);

/**
 * @brief SC64SS：初始化存档状态快捷键视图。
 *
 * @param menu 菜单主结构体指针。
 */
void view_hotkeys_init(menu_t *menu);

/**
 * @brief SC64SS：绘制存档状态快捷键视图。
 *
 * @param menu 菜单主结构体指针。
 * @param display 画面缓冲区指针。
 */
void view_hotkeys_display(menu_t *menu, surface_t *display);

/**
 * @brief SC64SS：初始化虚拟手柄记忆卡视图。
 *
 * @param menu 菜单主结构体指针。
 */
void view_virtual_pak_init(menu_t *menu);

/**
 * @brief SC64SS：绘制虚拟手柄记忆卡视图。
 *
 * @param menu 菜单主结构体指针。
 * @param display 画面缓冲区指针。
 */
void view_virtual_pak_display(menu_t *menu, surface_t *display);

/**
 * @brief SC64SS：保存在虚拟记忆卡旁边的游戏文件名，供记忆卡视图显示其名称。
 *
 * @param pak_path 记忆卡文件（sd:/savestates/paks/<check code>.pak）。
 * @param rom_name ROM 的文件名。
 */
void sc64ss_vpak_label_store(const char *pak_path, const char *rom_name);

/**
 * @brief SC64SS：一个新格式化的单存储体手柄记忆卡镜像，即游戏虚拟记忆卡的初始状态。
 *
 * @param img 要填充的 32 KiB 缓冲区。
 * @param crc1 ROM 校验码的高位字（用作记忆卡序列号的种子）。
 * @param crc2 ROM 校验码的低位字。
 */
void sc64ss_pak_format(uint8_t *img, uint32_t crc1, uint32_t crc2);

/**
 * @brief SC64SS：将游戏留在待处理文件夹中的截图移动到该游戏自己的文件夹。
 *
 * @param storage_prefix 存储前缀（"sd:"）。
 */
void sc64ss_shots_finish(const char *storage_prefix);
/**
 * @brief 在菜单中弹出错误提示
 *
 * @param menu 菜单主结构体指针
 * @param error_message 要显示的错误文本
 */
void menu_show_error(menu_t *menu, char *error_message);


/** @} */ /* view */

#endif // VIEWS_H__
