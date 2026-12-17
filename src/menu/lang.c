#include "lang.h"

lang_id_t g_current_lang = LANG_ZH_CN;

/* ========== 简体中文 ========== */
const char* table_zh_cn[] = {
    [STR_MENU_CONTROLLER_PAK]  = "记忆卡管理",
    [STR_MENU_SETTINGS]        = "菜单设置",
    [STR_MENU_RTC]             = "时间(RTC)设置",
    [STR_MENU_ABOUT]           = "关于菜单",
    [STR_MENU_FLASHCART]       = "烧录卡信息",
    [STR_MENU_SYSTEM_INFO]     = "N64 系统信息",

    [STR_CTX_PROPERTIES]       = "查看属性",
    [STR_CTX_DELETE]           = "删除选中项",
    [STR_CTX_SET_DEFAULT_DIR]  = "设为默认目录",
    [STR_CTX_EXTRACT]          = "解压文件",

    [STR_ACT_INFO]             = "A：信息",
    [STR_ACT_ENTER]            = "A：进入",
    [STR_ACT_LOAD]             = "A：加载",
    [STR_ACT_VIEW]             = "A：查看",
    [STR_ACT_BROWSE]           = "A：浏览",
    [STR_ACT_PLAY]             = "A：播放",
    [STR_ACT_OPEN]             = "A：打开",
    [STR_ACT_PLAY_VIDEO]       = "A：播放视频",

    [STR_BAR_SETTINGS]         = "Start：设置",
    [STR_BAR_OPTIONS]          = "R：选项",
    [STR_BAR_SCROLL_TABS]      = "C-▼▲ 快速滚动 | ◀ 标签页 ▶",

    [STR_ERR_OPEN_DIR]         = "无法打开目录",
    [STR_ERR_OPEN_ARCHIVE]     = "无法打开压缩包",
    [STR_ERR_DELETE_DIR]       = "无法删除目录\n目录可能非空",
    [STR_ERR_DELETE_FILE]      = "无法删除文件",
    [STR_ERR_REFRESH]          = "删除后无法刷新目录内容",
    [STR_ERR_GO_BACK]          = "无法返回上一级目录",
    [STR_ERR_JUMP_FILE]        = "跳转到指定文件失败",
    [STR_ERR_DIR_FAILED]       = "打开目录失败",

    [STR_SETTINGS_TITLE]            = "菜单设置编辑器",
    [STR_SETTINGS_RESET_CONFIRM]    = "是否重置所有设置？",
    [STR_SETTINGS_RESET_YES]        = "是",
    [STR_SETTINGS_RESET_NO]         = "取消",
    [STR_SETTINGS_RESET_MSG]        = "请重启 N64 以生效！",
    [STR_SETTINGS_REBOOT_NOTICE]    = "* 注意：该设置可能导致黑屏。",
    [STR_SETTINGS_REBOOT_LINE1]     = "  若出现问题，需手动编辑 SD 卡上的",
    [STR_SETTINGS_REBOOT_LINE2]     = "  menu/config.ini 以关闭该选项。",

    [STR_SETTING_SHOW_HIDDEN]       = "显示隐藏文件",
    [STR_SETTING_SOUNDFX]           = "音效",
    [STR_SETTING_BGM]               = "背景音乐",
    [STR_SETTING_PREVIEW]           = "自定义预览图",
    [STR_SETTING_PREVIEW_SOURCE]      = "预览图优先级",
    [STR_PREVIEW_SOURCE_BOXART]       = "Boxart 优先",
    [STR_PREVIEW_SOURCE_A3D]          = "labels.db 优先",
    [STR_SETTING_WRAP_FILE_LIST] = "列表循环滚动",
    [STR_SETTING_DEFAULT_DIR] = "默认目录",
    [STR_SETTING_SAVE_STATE_HOTKEYS] = "即时存档热键",
    [STR_SETTING_RESET_BUTTON] = "重置按钮",
    [STR_RESET_BUTTON_MENU] = "返回菜单",
    [STR_RESET_BUTTON_RESTART] = "重启游戏",
    [STR_SETTING_USE_SAVES_FOLDER]  = "使用存档文件夹",
    [STR_SETTING_SHOW_SAVES_FOLDER] = "显示存档文件夹",
    [STR_SETTING_SHOW_SAVE_FILES]   = "显示存档文件",
    [STR_SETTING_SHOW_CHEAT_FILES]  = "显示金手指文件",
    [STR_SETTING_PAL60]             = "PAL60 模式",
    [STR_SETTING_JOYBUS_RTC]        = "Joybus RTC（动物森林需关闭）",
    [STR_SETTING_LANGUAGE]          = "语言",
    [STR_SETTING_FAST_REBOOT]       = "快速重启 ROM",
    [STR_SETTING_LOADING_PROGRESS]  = "ROM 加载进度条",
    [STR_SETTING_AUTOLOAD_ROM]      = "自动加载 ROM",
    [STR_SETTING_HIDE_EXTENSIONS]   = "隐藏 ROM 扩展名",
    [STR_SETTING_HIDE_TAGS]         = "隐藏 ROM 标签",
    [STR_SETTING_RUMBLE]            = "震动反馈",
    [STR_SETTING_REMOVE_BACKGROUND] = "移除背景",

    [STR_SWITCH_ON]                 = "开启",
    [STR_SWITCH_OFF]                = "关闭",

    [STR_LANG_ZH_CN]                = "简体中文",
    [STR_LANG_EN_US]                = "English",
    [STR_LANG_JA_JP]                = "日本語",
    [STR_LANG_DE_DE]                = "Deutsch",
    [STR_LANG_FR_FR]                = "Français",

    [STR_ROM_DESC_NONE]                  = "暂无描述信息。",
    [STR_ROM_ERR_LOAD_IO]                = "加载 ROM 信息或配置时发生 I/O 错误",
    [STR_ROM_ERR_SAVE_IO]                = "保存 ROM 配置时发生 I/O 错误",
    [STR_ROM_ERR_NO_FILE]                = "无法打开 ROM 文件",
    [STR_ROM_ERR_UNKNOWN]                = "未知的 ROM 加载错误",

    [STR_ROM_ENDIAN_BIG]                 = "大端序（默认）",
    [STR_ROM_ENDIAN_LITTLE]              = "小端序（不支持）",
    [STR_ROM_ENDIAN_BYTE_SWAP]           = "字节交换",
    [STR_ROM_ENDIAN_UNKNOWN]             = "未知",

    [STR_ROM_MEDIA_CART]                 = "卡带",
    [STR_ROM_MEDIA_DISK]                 = "磁盘",
    [STR_ROM_MEDIA_CART_EXP]             = "卡带（可扩展）",
    [STR_ROM_MEDIA_DISK_EXP]             = "磁盘（可扩展）",
    [STR_ROM_MEDIA_ALECK64]              = "Aleck64",
    [STR_ROM_MEDIA_UNKNOWN]              = "未知",
    [STR_ROM_DEST_MARKET] = "发行地区",

    [STR_ROM_MARKET_JP_MULTI]            = "日文 & 英文",
    [STR_ROM_MARKET_BRAZIL]              = "巴西（葡萄牙文）",
    [STR_ROM_MARKET_CHINESE]             = "中文",
    [STR_ROM_MARKET_GERMAN]              = "德文",
    [STR_ROM_MARKET_NORTH_AMERICA]       = "美式英文",
    [STR_ROM_MARKET_FRENCH]              = "法文",
    [STR_ROM_MARKET_DUTCH]               = "荷兰文",
    [STR_ROM_MARKET_ITALIAN]             = "意大利文",
    [STR_ROM_MARKET_JAPANESE]            = "日文",
    [STR_ROM_MARKET_KOREAN]              = "韩文",
    [STR_ROM_MARKET_CANADIAN]            = "加拿大（英文 & 法文）",
    [STR_ROM_MARKET_SPANISH]             = "西班牙文",
    [STR_ROM_MARKET_AUSTRALIAN]          = "澳洲（英文）",
    [STR_ROM_MARKET_SCANDINAVIAN]        = "斯堪的纳维亚",
    [STR_ROM_MARKET_GATEWAY_NTSC]        = "LodgeNet / Gateway（NTSC）",
    [STR_ROM_MARKET_GATEWAY_PAL]         = "LodgeNet / Gateway（PAL）",
    [STR_ROM_MARKET_EUROPEAN_BASIC]      = "PAL（含英文）",
    [STR_ROM_MARKET_OTHER_X]             = "区域（非特定）",
    [STR_ROM_MARKET_OTHER_Y]             = "欧洲（非特定）",
    [STR_ROM_MARKET_OTHER_Z]             = "区域（未知）",
    [STR_ROM_MARKET_UNKNOWN]             = "未知",

    [STR_ROM_SAVE_NONE]                  = "无",
    [STR_ROM_SAVE_EEPROM_4K]             = "EEPROM 4kbit",
    [STR_ROM_SAVE_EEPROM_16K]            = "EEPROM 16kbit",
    [STR_ROM_SAVE_SRAM_256K]             = "SRAM 256kbit",
    [STR_ROM_SAVE_SRAM_768K]             = "SRAM 768kbit / 3 Bank",
    [STR_ROM_SAVE_SRAM_1M]               = "SRAM 1Mbit",
    [STR_ROM_SAVE_FLASHRAM_1M]           = "FlashRAM 1Mbit",
    [STR_ROM_SAVE_FLASHRAM_PKST2]        = "FlashRAM（口袋妖怪竞技场2）",
    [STR_ROM_SAVE_NONE_CPAK]            = "手柄记忆卡",
    [STR_ROM_SAVE_EEPROM_4K_CPAK]       = "EEPROM 4kbit | 手柄记忆卡",
    [STR_ROM_SAVE_EEPROM_16K_CPAK]      = "EEPROM 16kbit | 手柄记忆卡",
    [STR_ROM_SAVE_SRAM_256K_CPAK]       = "SRAM 256kbit | 手柄记忆卡",
    [STR_ROM_SAVE_SRAM_768K_CPAK]       = "SRAM 768kbit / 3 Bank | 手柄记忆卡",
    [STR_ROM_SAVE_SRAM_1M_CPAK]         = "SRAM 1Mbit | 手柄记忆卡",
    [STR_ROM_SAVE_FLASHRAM_1M_CPAK]     = "FlashRAM 1Mbit | 手柄记忆卡",
    [STR_ROM_SAVE_FLASHRAM_PKST2_CPAK]  = "FlashRAM（口袋妖怪竞技场2）| 手柄记忆卡",
    [STR_ROM_SAVE_UNKNOWN]               = "未知",

    [STR_ROM_TV_PAL]                     = "PAL",
    [STR_ROM_TV_NTSC]                    = "NTSC",
    [STR_ROM_TV_MPAL]                    = "MPAL",
    [STR_ROM_TV_UNKNOWN]                 = "未知",

    [STR_ROM_ERR_EXPANSION_REQUIRED_FOR_CHEATS] = "Datel 金手指需要 Expansion Pak",
    [STR_ROM_ERR_BOXART_SWAP_FAILED] = "切换封面图片失败",
    [STR_ROM_ERR_META_SKIPPED] = "部分元数据因大小限制被跳过",
    [STR_ROM_CREATING_SAVE] = "正在创建初始存档文件...",
    [STR_ROM_CLEAR_RDRAM] = "启动时清除 RDRAM",
    [STR_ROM_VARIANT] = "变体",
    [STR_ROM_UNKNOWN] = "未知 ROM",

    [STR_ROM_EXPANSION_REQUIRED]         = "必须",
    [STR_ROM_EXPANSION_RECOMMENDED]      = "推荐",
    [STR_ROM_EXPANSION_SUGGESTED]        = "建议",
    [STR_ROM_EXPANSION_FAULTY]           = "可能需要 ROM 补丁",
    [STR_ROM_EXPANSION_NONE]             = "不需要",

    [STR_ROM_PAK_SUPPORTED]              = "支持",
    [STR_ROM_PAK_UNUSED]                 = "不使用",

    [STR_ROM_CIC_5101]                   = "5101",
    [STR_ROM_CIC_5167]                   = "5167",
    [STR_ROM_CIC_6101]                   = "6101",
    [STR_ROM_CIC_7102]                   = "7102",
    [STR_ROM_CIC_x102]                   = "6102 / 7101",
    [STR_ROM_CIC_x103]                   = "6103 / 7103",
    [STR_ROM_CIC_x105]                   = "6105 / 7105",
    [STR_ROM_CIC_x106]                   = "6106 / 7106",
    [STR_ROM_CIC_8301]                   = "8301（64DD IPL）",
    [STR_ROM_CIC_8302]                   = "8302（64DD IPL）",
    [STR_ROM_CIC_8303]                   = "8303（64DD IPL）",
    [STR_ROM_CIC_8401]                   = "8401（64DD IPL）",
    [STR_ROM_CIC_8501]                   = "8501（64DD IPL）",
    [STR_ROM_CIC_UNKNOWN]                = "未知",
    [STR_ROM_INFO_UNKNOWN]               = "未指定",

    [STR_ROM_AGE_ADULT]                  = "仅限成人",
    [STR_ROM_AGE_MATURE]                 = "成熟",
    [STR_ROM_AGE_TEEN]                   = "青少年",
    [STR_ROM_AGE_10PLUS]                 = "10 岁以上",
    [STR_ROM_AGE_EVERYONE]               = "全年龄",
    [STR_ROM_AGE_NONE]                   = "无",

    [STR_ROM_AUTOLOAD_SET]               = "已设为开机自动加载",

    [STR_ROM_LOADING]                    = "正在加载 ROM...",
    [STR_ROM_EXTRA_INFO_TITLE]           = "额外 ROM 信息",
    [STR_ROM_ADVANCED_INFO_TITLE]        = "高级 ROM 信息",
    [STR_ROM_ACT_LOAD]                   = "A：加载并运行 ROM",
    [STR_ROM_ACT_BACK]                   = "B：返回",
    [STR_ROM_ACT_ADVANCED]               = "START：高级信息",
    [STR_ROM_ACT_SWITCH_COVER]           = "◀ 切换封面 ▶",
    [STR_ROM_ACT_EXTRA_INFO]             = "L｜Z：额外信息",
    [STR_ROM_ACT_OPTIONS]               = "R：高级选项",

    [STR_ROM_AUTO]              = "自动",
    [STR_ROM_SET_CIC]           = "设置 CIC 类型",
    [STR_ROM_SET_SAVE]          = "设置存档类型",
    [STR_ROM_SET_TV]            = "设置电视制式",
    [STR_ROM_AUTOLOAD]          = "设为开机自动加载",
    [STR_ROM_CHEATS]            = "使用金手指",
    [STR_ROM_DATEL_EDITOR]      = "Datel 金手指编辑器",
    [STR_ROM_PATCHES]           = "使用补丁",
    [STR_ROM_ADD_FAVORITE]      = "添加到收藏夹",
    [STR_ROM_TITLE]             = "标题",
    [STR_ROM_AGE]               = "年龄分级",
    [STR_ROM_RELEASE_DATE]      = "发行日期",
    [STR_ROM_AUTHOR]            = "作者",
    [STR_ROM_WEBSITE]           = "网站",
    [STR_ROM_LICENSE]           = "许可证",
    [STR_ROM_GAME_CODE]         = "游戏代码",
    [STR_ROM_MEDIA_TYPE]        = "媒体类型",
    [STR_ROM_VERSION]           = "版本",
    [STR_ROM_CIC]               = "CIC",
    [STR_ROM_BOOT_ADDR]         = "启动地址",
    [STR_ROM_SDK_VER]           = "SDK 版本",
    [STR_ROM_CLOCK_RATE]        = "时钟频率",
    [STR_ROM_CHECK_CODE]        = "校验码",
    [STR_ROM_ENDIANNESS]        = "字节序",
    [STR_ROM_EXPANSION_PAK]     = "4MB扩展卡",
    [STR_ROM_RUMBLE_PAK]        = "震动包",
    [STR_ROM_TRANSFER_PAK]      = "GB 联动",
    [STR_ROM_SAVE_TYPE]         = "存档类型",
    [STR_ROM_TV_SYSTEM]         = "电视制式",

    [STR_CPAK_RESTORE_TITLE]         = "手柄记忆卡 存档镜像",
    [STR_CPAK_RESTORE_CONFIRM]       = "是否将此镜像恢复到手柄记忆卡？\n\n当前控制器：%d\n\nA：确认恢复    B：取消\n◀ / ▶：切换控制器",
    [STR_CPAK_RESTORE_YES]          = "确认恢复",
    [STR_CPAK_RESTORE_NO]           = "取消",
    [STR_CPAK_RESTORE_SWITCH]       = "◀ / ▶：切换控制器",
    [STR_CPAK_RESTORE_WRITING]      = "正在写入手柄记忆卡...",
    [STR_CPAK_ERR_NO_CPAK]          = "控制器 %d 未检测到手柄记忆卡！",
    [STR_CPAK_ERR_MALLOC]           = "内存分配失败！",
    [STR_CPAK_ERR_OPEN_FILE]        = "无法打开存档镜像文件！",
    [STR_CPAK_ERR_SEEK]             = "文件定位失败！",
    [STR_CPAK_ERR_FILESIZE]         = "无法获取文件大小！",
    [STR_CPAK_ERR_PROBE]            = "无法检测手柄记忆卡（错误码 %d）！",
    [STR_CPAK_ERR_TOO_LARGE]        = "镜像过大（%d 区块），控制器仅支持 %d 区块！",
    [STR_CPAK_ERR_READ]             = "读取镜像文件失败！",
    [STR_CPAK_ERR_WRITE]            = "写入区块 %d 失败（错误码 %d）！",
    [STR_CPAK_ERR_WRITE_INCOMPLETE] = "区块 %d 写入不完整：%d / %zu 字节",
    [STR_CPAK_SUCCESS]              = "控制器 %d 的存档已恢复完成！",


    [STR_CPAK_TITLE]                    = "手柄记忆卡管理器\n",
    [STR_CPAK_CONTROLLER]               = "\n控制器：< %d >\n",
    [STR_CPAK_DETECTED]                 = "       已检测到手柄记忆卡",
    [STR_CPAK_NOT_DETECTED]             = "       未检测到手柄记忆卡",
    [STR_CPAK_CORRUPTED]                = "       手柄记忆卡已损坏",
    [STR_CPAK_FREE_PAGES]               = "空闲区块",
    [STR_CPAK_COL_HEADER_NAME]   = "名称",
    [STR_CPAK_COL_HEADER_CODE]   = "代码",
    [STR_CPAK_COL_HEADER_EXT]    = "扩展",
    [STR_CPAK_COL_HEADER_SIZE]   = "大小[区块]",
    [STR_CPAK_RTC_DISABLED]             = "未启用 RTC\n",
    [STR_CPAK_ACT_BACKUP_FULL]          = "A：备份整个记忆卡\n",
    [STR_CPAK_ACT_BACK]                 = "B：返回\n",
    [STR_CPAK_ACT_BACKUP_NOTE]          = "L｜Z：备份单个存档项\n",
    [STR_CPAK_ACT_OPTIONS]              = "R：选项\n",
    [STR_CPAK_ACT_FORMAT]               = "A：格式化手柄记忆卡\n",
    [STR_CPAK_ACT_SWITCH_PORT]          = "\n◀ 切换控制器 ▶\n",
    [STR_CPAK_ERROR]                    = "错误",
    [STR_CPAK_PRESS_A_CONTINUE]         = "按 A 继续。",
    [STR_CPAK_FORMAT_COMPLETE]          = "手柄记忆卡已格式化。\n\n",
    [STR_CPAK_DUMP_SAVED_TO]            = "记忆卡已保存至：\n",
    [STR_CPAK_NOTE_SAVED_TO]            = "存档项已保存至：\n",
    [STR_CPAK_NOTE_DELETED]             = "存档项",
    [STR_CPAK_FROM_PAK]                 = "已从手柄记忆卡删除。",
    [STR_CPAK_CONFIRM_FULL_DUMP]        = "是否备份当前手柄记忆卡？\n\n",
    [STR_CPAK_SELECT_NOTE_DUMP]         = "选择要备份的存档项：\n\n",
    [STR_CPAK_SELECT_NOTE_DELETE]       = "选择要删除的存档项：\n\n",
    [STR_CPAK_CURRENT_NOTE]             = "当前存档项",
    [STR_CPAK_CONFIRM_A]                = "A：确认",
    [STR_CPAK_CONFIRM_B]                = "B：取消",
    [STR_CPAK_NAV_UP_DOWN]              = "▼▲：切换存档项",
    [STR_CPAK_NAV_LEFT_RIGHT]           = "◀▶：切换存档项",
    [STR_CPAK_CONFIRM_FORMAT]           = "是否格式化手柄记忆卡？\n\n",
    [STR_CPAK_RESTORE_FULL_INFO]        = "要恢复完整记忆卡镜像，请选择扩展名为\n",
    [STR_CPAK_RESTORE_FULL_EXT]         = "\".mpk\" 或 \".pak\" 的文件。\n\n",
    [STR_CPAK_RESTORE_NOTE_INFO]        = "要恢复单个存档项，请选择扩展名为\n",
    [STR_CPAK_RESTORE_NOTE_EXT]         = "\".mpkn\" 或 \".paknote\" 的文件。\n\n",
    [STR_CPAK_FORMAT_FAILED]            = "控制器 %d 格式化失败！\n错误码：%d",
    [STR_CPAK_CREATE_FILE_FAILED]       = "无法创建文件：%s",
    [STR_CPAK_MEM_ALLOC_FAILED]         = "内存分配失败！",
    [STR_CPAK_READ_BANK_FAILED]         = "读取区块 %d 失败（错误码 %d）",
    [STR_CPAK_WRITE_FILE_FAILED]        = "写入文件失败：%s",
    [STR_CPAK_NOTE_NOT_FOUND]           = "控制器 %d 未找到存档项 %d！",
    [STR_CPAK_CREATE_NOTE_FAILED]       = "无法创建存档项镜像：%s",
    [STR_CPAK_WRITE_NOTE_FAILED]        = "写入存档项镜像失败！",
    [STR_CPAK_DELETE_FAILED]            = "删除存档项失败：%s",
    [STR_CPAK_NO_DATA]                  = "控制器 %d 的记忆卡中没有数据！",
    [STR_CPAK_BACKING_UP_NOTE]          = "正在备份存档项…\n\n存档项编号：N.%02d\n\n请勿关闭电源。",
    [STR_CPAK_SAVING]                   = "正在保存手柄记忆卡…",
    [STR_CPAK_SAVING_NOTE]              = "正在保存手柄记忆卡存档项…",
    [STR_CPAK_MENU_FORMAT]              = "格式化手柄记忆卡",
    [STR_CPAK_MENU_DELETE_NOTE]         = "删除单个存档项",
    [STR_CPAK_MENU_RESTORE_FULL]        = "恢复完整记忆卡镜像",
    [STR_CPAK_MENU_RESTORE_NOTE]        = "恢复单个存档项镜像",
    [STR_CPAK_NOTE_DUMP_TITLE]             = "手柄记忆卡 存档项镜像",
    [STR_CPAK_NOTE_DUMP_RESTORE_CONFIRM]   = "是否将此存档项镜像恢复到手柄记忆卡？\n\n当前控制器：%d\n\nA：确认恢复    B：取消\n◀ / ▶：切换控制器",
    [STR_CPAK_NOTE_DUMP_WRITING]           = "正在恢复手柄记忆卡存档项...",
    [STR_CPAK_NOTE_DUMP_ERR_NO_CPAK]       = "控制器 %d 未检测到手柄记忆卡！",
    [STR_CPAK_NOTE_DUMP_ERR_MOUNT]         = "控制器 %d 的手柄记忆卡挂载失败！",
    [STR_CPAK_NOTE_DUMP_ERR_FULL]          = "控制器 %d 的手柄记忆卡已满！\n（需要 1 个槽位，可用 0 个）",
    [STR_CPAK_NOTE_DUMP_ERR_OPEN_SOURCE]   = "无法打开源文件：%s",
    [STR_CPAK_NOTE_DUMP_ERR_NO_SPACE]      = "控制器 %d 空间不足！\n（需要 %d 区块，可用 %d 区块）",
    [STR_CPAK_NOTE_DUMP_ERR_UNIQUE_NAME]   = "无法为 %s 生成唯一文件名",
    [STR_CPAK_NOTE_DUMP_ERR_CREATE_DEST]   = "无法创建目标文件：%s",
    [STR_CPAK_NOTE_DUMP_ERR_WRITE]         = "写入目标文件失败！",
    [STR_CPAK_NOTE_DUMP_SUCCESS]           = "控制器 %d 的存档项已恢复完成！",

    /* Datel 金手指代码编辑器 */
    [STR_DATEL_TITLE]            = "Datel 金手指编辑器",
    [STR_DATEL_NO_CODES]         = "^%02X** 未找到金手指 **",
    [STR_DATEL_STATUS_ENABLED]    = "启用",
    [STR_DATEL_STATUS_DISABLED]   = "关闭",
    [STR_DATEL_SAVE_CONFIRM]      = "是否覆盖文件？\n\nA：是    B：否",

    [STR_DATEL_MENU_TOGGLE]      = "启用 / 禁用",
    [STR_DATEL_MENU_DISABLE_ALL] = "禁用所有",
    [STR_DATEL_MENU_ENABLE_ALL]  = "启用所有",
    [STR_DATEL_MENU_EDIT]        = "编辑选中项",
    [STR_DATEL_MENU_EDIT_ADDRESS]= "编辑地址",
    [STR_DATEL_MENU_EDIT_VALUE]  = "编辑数值",
    [STR_DATEL_MENU_RESET]       = "重置选中项",

    [STR_DATEL_ACT_APPLY]        = "A：应用到 ROM\nB：返回",
    [STR_DATEL_ACT_BACK]         = "B：返回",
    [STR_DATEL_ACT_SAVE]         = "L｜Z：保存修改\n  R：选项",
    [STR_DATEL_ACT_OPTIONS]      = "R：选项",

    /* 错误提示界面 */
    [STR_ERROR_UNKNOWN]  = "发生未知错误",

    /* ZIP 内文件解压界面 */
    [STR_EXTRACT_ERR_EXISTS]   = "文件已存在",
    [STR_EXTRACT_ERR_MKDIR]    = "无法创建目录",
    [STR_EXTRACT_ERR_EXTRACT]  = "解压文件失败",
    [STR_EXTRACT_ERR_CREATE]   = "无法创建文件",
    [STR_EXTRACT_ERR_STAT]     = "无法获取压缩文件信息",
    [STR_EXTRACT_EXTRACTING]   = "正在解压文件...",
    [STR_EXTRACT_COMMENT]      = " 注释：\n\n%s",
    [STR_EXTRACT_ACT_EXTRACT]  = "A：解压\nB：退出",
    [STR_EXTRACT_ACT_EXIT]     = "\nB：退出",

    /* 致命错误界面 */
    [STR_FAULT_TITLE]          = "⚠ 发生致命错误 ⚠\n\n%s\n\n%s",
    [STR_FAULT_FIRMWARE_MSG]   = "最低支持的固件版本：\n64Drive：2.05 及以上\nEverDrive-64：??? 及以上\nSummerCart64：2.17.0 及以上",

    /* 文件信息查看界面 */
    [STR_FILE_INFO_ERR_STAT]        = "无法获取文件信息",
    [STR_FILE_INFO_ACT_RESTORE_FULL]= "A：恢复至手柄记忆卡\nB：返回",
    [STR_FILE_INFO_ACT_RESTORE_NOTE]= "A：恢复存档项至手柄记忆卡\nB：返回",
    [STR_FILE_INFO_ACT_EXIT]        = "\nB：退出",

    /* 烧录卡信息界面 */
    [STR_FLASHCART_TITLE]                     = "烧录卡信息",
    [STR_FLASHCART_TYPE] = "类型：\n  %s\n\n固件：\n  版本：%s\n\n功能：\n"
                           "  虚拟 64DD：      %s\n"
                           "  实时时钟（RTC）： %s\n"
                           "  USB 调试：        %s\n"
                           "  自动 CIC：        %s\n"
                           "  区域自动检测：    %s\n"
                           "  存档回写：        %s\n"
                           "  自动固件更新：    %s\n"
                           "  快速 ROM 重启：   %s\n"
                           "  按钮：            %s\n"
                           "  诊断：            %s",
    [STR_FLASHCART_TYPE_64DRIVE]              = "64Drive",
    [STR_FLASHCART_TYPE_EDX]                  = "EverDrive-64 X 系列",
    [STR_FLASHCART_TYPE_ED]                   = "EverDrive-64 V 系列",
    [STR_FLASHCART_TYPE_SC]                   = "SummerCart64",
    [STR_FLASHCART_EMULATOR]                  = "模拟器？",
    [STR_FLASHCART_FEATURE_SUPPORTED]         = "支持",
    [STR_FLASHCART_FEATURE_UNSUPPORTED]       = "不支持",
    [STR_FLASHCART_ACT_BACK]                  = "\nB：返回",
[STR_FLASHCART_BTN_PRESSED]  = "已按下",
    [STR_FLASHCART_BTN_RELEASED] = "已释放",

    /* 收藏夹与历史记录界面 */
    [STR_BOOKKEEPING_ACT_LOAD]      = "A：加载游戏\n\n",
    [STR_BOOKKEEPING_ACT_REMOVE]    = "R：移除条目\n\n",
    [STR_BOOKKEEPING_ACT_SWITCH_TAB]= "◀ 切换标签页 ▶\n\n",

    /* PNG 图片查看器界面 */
    [STR_IMAGE_ERR_INTERNAL]   = "PNG 解码器内部错误",
    [STR_IMAGE_ERR_BUSY]       = "PNG 解码正在进行中",
    [STR_IMAGE_ERR_OOM]        = "内存不足，无法解码 PNG",
    [STR_IMAGE_ERR_NO_FILE]    = "无法打开 PNG 文件",
    [STR_IMAGE_ERR_BAD_FILE]   = "无效的 PNG 文件",
    [STR_IMAGE_ERR_UNKNOWN]    = "未知的 PNG 解码错误",
    [STR_IMAGE_LOADING]        = "正在加载图片...",
    [STR_IMAGE_SET_BG_CONFIRM] = "是否将 %s 设为背景图片？\n\nA：是    B：取消",
    [STR_IMAGE_SET_BG_PREPARING]= "正在准备背景图片...",

    /* 64DD 磁盘加载界面 */
    [STR_LOAD_DISK_ERR_IO]              = "加载 64DD 磁盘信息时发生 I/O 错误",
    [STR_LOAD_DISK_ERR_NO_FILE]         = "无法打开 64DD 磁盘文件",
    [STR_LOAD_DISK_ERR_INVALID]         = "无效的 64DD 磁盘文件",
    [STR_LOAD_DISK_ERR_UNKNOWN]         = "未知的磁盘加载错误",
    [STR_LOAD_DISK_ERR_ROM_IO]          = "加载 ROM 信息或配置时发生 I/O 错误",
    [STR_LOAD_DISK_ERR_ROM_SAVE_IO]     = "保存 ROM 配置时发生 I/O 错误",
    [STR_LOAD_DISK_ERR_ROM_NO_FILE]     = "无法打开 ROM 文件",
    [STR_LOAD_DISK_ERR_ROM_UNKNOWN]     = "未知的 ROM 加载错误",
    [STR_LOAD_DISK_REGION_DEV]          = "开发版",
    [STR_LOAD_DISK_REGION_JP]           = "日本",
    [STR_LOAD_DISK_REGION_USA]          = "美国",
    [STR_LOAD_DISK_REGION_UNKNOWN]      = "未知",
    [STR_LOAD_DISK_MENU_FAVORITE]       = "添加到收藏夹",
    [STR_LOAD_DISK_TITLE]              = "64DD 磁盘信息\n%s",
    [STR_LOAD_DISK_NO_DESC]            = "\n\n\n\t%.120s\n",
    [STR_LOAD_DISK_WITH_ROM]           = "\n\n\n\n\n\n\n\n%s%s\n",
    [STR_LOAD_DISK_INFO]               = "\n\n\n\n\n\n\n\n\n%s%s\n",
    [STR_LOAD_DISK_SWAP_SLOTS]         = "\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\t\t1：%s\n\t\t2：%s\n\t\t3：%s\n",
    [STR_LOAD_DISK_ACT_LOAD]           = "A：加载并运行 64DD 磁盘\nB：退出\n",
    [STR_LOAD_DISK_ACT_EXIT]           = "B：退出\n",
    [STR_LOAD_DISK_ACT_COMBINED]       = "L｜Z：与 ROM 一起加载\n  R：选项\n",
    [STR_LOAD_DISK_ACT_OPTIONS]        = "L｜Z：与 ROM 一起加载\n  R：选项\n",
    [STR_LOAD_DISK_ACT_OPTIONS_ONLY]   = "\nR：选项\n",
    [STR_LOAD_DISK_PROGRESS]           = "正在加载 64DD 磁盘...",
    [STR_LOAD_DISK_ERR_INVALID_INDEX]  = "无效的选中索引",
    [STR_LOAD_DISK_ERR_EMPTY_ITEM]     = "选中项为空或没有磁盘路径",
    [STR_LOAD_DISK_EMPTY_SLOT]      = "空",
    [STR_LOAD_DISK_WITH_ROM_LABEL]  = "使用 Game Pak：\t",

    /* 模拟器 ROM 加载界面 */
    [STR_LOAD_EMU_NAME_NES]        = "任天堂 Famicom（NES）",
    [STR_LOAD_EMU_NAME_SNES]       = "任天堂 Super Famicom（SNES）",
    [STR_LOAD_EMU_NAME_GB]         = "任天堂 GAMEBOY",
    [STR_LOAD_EMU_NAME_GBC]        = "任天堂 GAMEBOY Color",
    [STR_LOAD_EMU_NAME_SEGA_8BIT]  = "世嘉 8 位主机",
    [STR_LOAD_EMU_NAME_CHANNELF]   = "Fairchild Channel F",
    [STR_LOAD_EMU_NAME_ZXSPECTRUM] = "Sinclair ZX Spectrum",
    [STR_LOAD_EMU_NAME_MSX]        = "Microsoft MSX",
    [STR_LOAD_EMU_NAME_DEV]        = "开发模拟器",
    [STR_LOAD_EMU_NAME_UNKNOWN]    = "未知平台",
    [STR_LOAD_EMU_TITLE]           = "加载模拟器 ROM\n",
    [STR_LOAD_EMU_INFO]            = "\n\n模拟平台：%s\nROM 名称：%s",
    [STR_LOAD_EMU_ACT_LOAD]        = "A：加载并运行模拟器 ROM\nB：退出",
    [STR_LOAD_EMU_ACT_EXIT]        = "B：退出",
    [STR_LOAD_EMU_PROGRESS]        = "正在加载模拟器 ROM...",
    [STR_LOAD_EMU_ERR_UNSUPPORTED] = "不支持的 ROM 类型",

    /* MP3 / FLAC 音乐播放器界面 */
    [STR_MUSIC_ERR_OOM]             = "内存不足",
    [STR_MUSIC_ERR_IO]              = "I/O 错误",
    [STR_MUSIC_ERR_NO_FILE]         = "未加载音频文件",
    [STR_MUSIC_ERR_INVALID]         = "无效的音频文件",
    [STR_MUSIC_ERR_UNKNOWN]         = "未知错误",
    [STR_MUSIC_ACT_PLAY]            = "播放",
    [STR_MUSIC_ACT_PAUSE]           = "暂停",
    [STR_MUSIC_ACT_REPLAY]          = "重新播放",
    [STR_MUSIC_ACT_EXIT]            = "退出",
    [STR_MUSIC_ACT_SEEK]            = "◀ 快退 | 快进 ▶",
    [STR_MUSIC_ACT_NEXT]            = "▼ 下一曲",
    [STR_MUSIC_LOADING]             = "加载中...",
    [STR_MUSIC_PLAYBACK_NORMAL]     = "顺序播放",
    [STR_MUSIC_PLAYBACK_LOOP]       = "循环播放",
    [STR_MUSIC_PLAYBACK_REPEAT_ONE] = "单曲循环",
    [STR_MUSIC_PLAYBACK_SHUFFLE]    = "随机播放",
    [STR_MUSIC_PLAYBACK_PARTY]      = "派对模式",

    /* 实时时钟（RTC）设置界面 */
    [STR_RTC_DAY_SUN]    = "周日",
    [STR_RTC_DAY_MON]    = "周一",
    [STR_RTC_DAY_TUE]    = "周二",
    [STR_RTC_DAY_WED]    = "周三",
    [STR_RTC_DAY_THU]    = "周四",
    [STR_RTC_DAY_FRI]    = "周五",
    [STR_RTC_DAY_SAT]    = "周六",
    [STR_RTC_EDITOR_LABEL_YEAR] = "年",
    [STR_RTC_EDITOR_LABEL_MONTH]= "月",
    [STR_RTC_EDITOR_LABEL_DAY]  = "日",
    [STR_RTC_EDITOR_LABEL_HOUR] = "时",
    [STR_RTC_EDITOR_LABEL_MIN]  = "分",
    [STR_RTC_EDITOR_LABEL_SEC]  = "秒",
    [STR_RTC_EDITOR_LABEL_DOW]  = "星期",
    [STR_RTC_TITLE]             = "调整实时时钟（RTC）",
    [STR_RTC_INSTRUCTION]       = "按 A 键可设置日期与时间。\n也可通过 USB 终端工具或支持 RTC 的 N64 游戏进行设置。",
    [STR_RTC_CURRENT_TIME]      = "当前日期与时间：%s\n",
    [STR_RTC_UNSUPPORTED]       = "此烧录卡不支持实时时钟。",
    [STR_RTC_UNKNOWN]           = "未知",
    [STR_RTC_ACT_ADJUST]        = "A：调整时间\nB：返回",
    [STR_RTC_ACT_BACK_ONLY]     = "\nB：返回",
    [STR_RTC_EDIT_ACT_ADJUST]   = "↑↓：调整数值\n◀▶：切换字段",
    [STR_RTC_EDIT_ACT_SWITCH]   = "◀▶：切换字段",
    [STR_RTC_EDIT_ACT_SAVE]     = "R：保存\nB：取消",
    [STR_RTC_EDIT_ACT_CANCEL]   = "B：取消",
    [STR_RTC_ERR_SET_FAILED]    = "无法设置 RTC 时间",
    [STR_RTC_ERR_NOT_WRITABLE]  = "RTC 不可写入",

    /* N64 系统信息界面 */
    [STR_SYS_INFO_TITLE]                  = "N64 系统信息",
    [STR_SYS_INFO_EXP_PAK_INSTALLED]      = "已",
    [STR_SYS_INFO_EXP_PAK_NOT_INSTALLED]  = "未",
    [STR_SYS_INFO_JOYPAD_CONNECTED]       = "已",
    [STR_SYS_INFO_JOYPAD_DISCONNECTED]    = "未",
    [STR_SYS_INFO_ACCESSORY_RUMBLE]       = "［震动包］",
    [STR_SYS_INFO_ACCESSORY_MEMPAK]      = "［记忆卡］",
    [STR_SYS_INFO_ACCESSORY_TRANSFER]     = "［传输卡］",
    [STR_SYS_INFO_ACCESSORY_BIOSENSOR]    = "［生物传感器］",
    [STR_SYS_INFO_ACCESSORY_SNAPSTATION]  = "［照相底座］",
    [STR_SYS_INFO_ACCESSORY_NONE]         = "",
    [STR_SYS_INFO_ACCESSORY_UNKNOWN]      = "［未知外设］",
    [STR_SYS_INFO_ACCESSORY_INVALID]      = "［无效手柄］",
    [STR_SYS_INFO_DRIVE_YES]          = "已连接",
    [STR_SYS_INFO_DRIVE_NO]          = "未连接",

    [STR_SYS_INFO_ACT_BACK]               = "\nB：退出",
    [STR_SYS_INFO_BODY]                   = "\n\n4MB扩展卡：%s安装\n主机制式：%s\n\n手柄 1：%s连接 %s\n手柄 2：%s连接 %s\n手柄 3：%s连接 %s\n手柄 4：%s连接 %s\n\n\n物理磁盘驱动器：%s\n",
    
    /* 文本查看器界面 */
    [STR_TEXT_ERR_ALLOC]      = "无法为文本文件分配内存",
    [STR_TEXT_ERR_OPEN]       = "无法打开文本文件",
    [STR_TEXT_ERR_STAT]       = "无法获取文本文件大小",
    [STR_TEXT_ERR_EMPTY]      = "文本文件为空",
    [STR_TEXT_ERR_TOO_LARGE]  = "文本文件过大，无法显示",
    [STR_TEXT_ERR_READ]       = "无法读取文本内容",
    [STR_TEXT_ERR_CLOSE]      = "无法关闭文本文件",
    [STR_TEXT_ACT_SCROLL]     = "A：",
    [STR_TEXT_ACT_SCROLL_HINT]= "↑↓：滚动文本",
    [STR_TEXT_ACT_BACK]       = "B：返回",

    /* 视频播放器界面 */
    [STR_VIDEO_CS_BT601_TV]    = "BT.601 电视标准",
    [STR_VIDEO_CS_BT601_FULL]  = "BT.601 全范围",
    [STR_VIDEO_CS_BT709_TV]    = "BT.709 电视标准",
    [STR_VIDEO_CS_BT709_FULL]  = "BT.709 全范围",
    [STR_VIDEO_CS_UNKNOWN]     = "未知格式",
    [STR_VIDEO_INFO_TIME]      = "\n\n\n\n 播放时间：\n  %s\n\n 视频分辨率：\n  %dx%d\n\n 视频帧率：\n  %.1f FPS\n\n 色彩空间：\n  %s",
    [STR_VIDEO_INFO_RESOLUTION]= "%dx%d",
    [STR_VIDEO_INFO_FRAMERATE] = "%.1f FPS",
    [STR_VIDEO_INFO_COLORSPACE]= "%s",
    [STR_VIDEO_ERR_RESOLUTION] = "视频规格不支持：需 320x240 以内，宽为 32 的倍数，高为 16 的倍数",

    /* 文件信息组件 */
    [STR_FILE_TYPE_DIR]          = " 类型：目录\n",
    [STR_FILE_TYPE_N64_ROM]      = " 类型：N64 游戏 ROM\n",
    [STR_FILE_TYPE_TEXT]         = " 类型：文本文件\n",
    [STR_FILE_TYPE_CONFIG]       = " 类型：配置文件\n",
    [STR_FILE_TYPE_SAVE]        = " 类型：N64 存档文件\n",
    [STR_FILE_TYPE_PATCH]        = " 类型：ROM 补丁文件\n",
    [STR_FILE_TYPE_ARCHIVE]      = " 类型：压缩包\n",
    [STR_FILE_TYPE_IMAGE]        = " 类型：图片文件\n",
    [STR_FILE_TYPE_AUDIO]        = " 类型：音频文件\n",
    [STR_FILE_TYPE_PAK_DUMP]    = " 类型：手柄记忆卡 完整存档\n",
    [STR_FILE_TYPE_PAK_NOTE]    = " 类型：手柄记忆卡 存档项\n",
    [STR_FILE_TYPE_EMULATOR]    = " 类型：模拟器 ROM\n",
    [STR_FILE_TYPE_CHEAT]       = " 类型：金手指文件\n",
    [STR_FILE_TYPE_UNKNOWN]     = " 类型：未知文件\n",
    [STR_FILE_INFO_TITLE]       = "文件信息\n\n%s",
    [STR_FILE_INFO_MODE_DIR]    = "目录",
    [STR_FILE_INFO_MODE_FILE]   = "文件",
    [STR_FILE_INFO_ZIP_ENCRYPTED]= "（加密）",
    [STR_FILE_INFO_ZIP_READONLY]= "（只读）",
    [STR_FILE_INFO_ZIP_NORMAL]  = "",
    [STR_FILE_INFO_ZIP_DETAIL]  = "\n\n\n\n 实际大小：%llu 字节\n 压缩大小：%llu 字节\n 属性：%s %s %s\n%s 修改时间：%s CRC32：%08X",
    [STR_FILE_INFO_DIR_DETAIL]  = "\n\n\n\n 属性：%s %s\n%s 修改时间：%s",
    [STR_FILE_INFO_FILE_DETAIL] = "\n\n\n\n 大小：%llu 字节\n 属性：%s %s\n%s 修改时间：%s",

    /* 文件列表组件 */
    [STR_FILE_LIST_EMPTY]       = "\n^%02X** 空目录 **",
    [STR_FILE_LIST_DIR_ICON]    = "[目录] ",
    [STR_FILE_LIST_SIZE_UNKNOWN]= "未知",
    [STR_FILE_LIST_SIZE_EMPTY]  = "空",
    [STR_FILE_LIST_SIZE_BYTES]  = "%lld 字节",
    [STR_FILE_LIST_SIZE_KB]     = "%lld KB",
    [STR_FILE_LIST_SIZE_MB]     = "%lld MB",
    [STR_FILE_LIST_SIZE_GB]     = "%lld GB",

    /* 标签页组件 */
    [STR_TAB_FILES]      = "文件",
    [STR_TAB_HISTORY]    = "历史记录",
    [STR_TAB_FAVORITES]  = "收藏夹",

    [STR_ABOUT_TITLE]               = "菜单信息",
    [STR_ABOUT_CART_TYPE]           = "卡类型",
    [STR_ABOUT_MENU_VERSION]        = "菜单版本",
    [STR_ABOUT_BUILD_TIME]          = "构建时间",
    [STR_ABOUT_SDK]                 = "libdragon SDK",
    [STR_ABOUT_GET_LATEST]          = "获取最新菜单版本",
    [STR_ABOUT_AUTHORS]             = "作者",
    [STR_ABOUT_TRANSLATOR_LABEL]    = "汉化",
    [STR_ABOUT_TRANSLATOR_NAME]     = "几米天空[EME](QQ:3412975)",
    [STR_ABOUT_LICENSE]             = "本菜单基于 AGPL-3.0 许可证发布。",
    [STR_ABOUT_OSS_LIBS_TITLE]      = "使用的开源库软件",
    [STR_ABOUT_ACT_BACK]            = "B：退出",
    [STR_ABOUT_ACT_OSS]             = "L｜Z：查看使用的开源库",
};

/* =========================
   语言切换
   ========================= */
void lang_set(lang_id_t lang) {
    if (lang < LANG_COUNT) {
        g_current_lang = lang;
    }

    ui_components_file_list_text_init();
    ui_components_tabs_text_init();
    view_browser_text_init();
    view_settings_text_init();
    view_controller_pakfs_text_init();
    view_datel_code_editor_text_init();
    view_load_disk_text_init();
    view_load_rom_text_init();
}

/* =========================
   日期时间格式化（多语言）
   ========================= */
char* format_datetime(const time_t *timestamp) {
    static char buf[128];
    struct tm *tm = localtime(timestamp);
    if (tm == NULL) {
        buf[0] = '\0';
        return buf;
    }

    static const char *zh_week[] =
        {"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};
    static const char *en_week[] =
        {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char *ja_week[] =
        {"日曜日","月曜日","火曜日","水曜日","木曜日","金曜日","土曜日"};
    static const char *de_week[] =
        {"So","Mo","Di","Mi","Do","Fr","Sa"};
    static const char *fr_week[] =
        {"dim.","lun.","mar.","mer.","jeu.","ven.","sam."};

    switch (g_current_lang) {
        case LANG_ZH_CN:
            snprintf(buf, sizeof(buf),
                "%04d年%02d月%02d日 %s %02d:%02d",
                tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                zh_week[tm->tm_wday], tm->tm_hour, tm->tm_min);
            break;

        case LANG_JA_JP:
            snprintf(buf, sizeof(buf),
                "%04d年%02d月%02d日(%s) %s %02d:%02d",
                tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                ja_week[tm->tm_wday],
                tm->tm_hour < 12 ? "午前" : "午後",
                tm->tm_hour % 12, tm->tm_min);
            break;

        case LANG_DE_DE:
            snprintf(buf, sizeof(buf),
                "%02d.%02d.%04d %s %02d:%02d",
                tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900,
                de_week[tm->tm_wday], tm->tm_hour, tm->tm_min);
            break;

        case LANG_FR_FR:
            snprintf(buf, sizeof(buf),
                "%02d/%02d/%04d %s %02d:%02d",
                tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900,
                fr_week[tm->tm_wday], tm->tm_hour, tm->tm_min);
            break;

        default: /* LANG_EN_US */
            snprintf(buf, sizeof(buf),
                "%04d-%02d-%02d %s %02d:%02d",
                tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                en_week[tm->tm_wday], tm->tm_hour, tm->tm_min);
            break;
    }

    return buf;
}

/* ========== 分发表 ========== */
const char* const * const lang_tables[LANG_COUNT] = {
    [LANG_ZH_CN] = table_zh_cn,
    [LANG_EN_US] = table_en_us,
    [LANG_JA_JP] = table_ja_jp,
    [LANG_DE_DE] = table_de_de,
    [LANG_FR_FR] = table_fr_fr,
};

/* =========================
   字符串查询
   ========================= */
const char* lang_get_string(str_id_t id) {
    if (id >= STR_COUNT) return "";
    const char *s = lang_tables[g_current_lang][id];
    return s ? s : "";
}
