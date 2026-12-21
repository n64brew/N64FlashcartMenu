/**
 * @file rom_info.h
 * @brief N64 ROM 数据库。
 * @note 仅适用于 N64 ROM，通过检查文件的前 4096 字节工作。
 * @ingroup menu 
 */

#ifndef ROM_INFO_H__
#define ROM_INFO_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "path.h"

#define ROM_METADATA_MAX_SCREENSHOTS 8

/** @brief 共享 ROM 元数据数据库的基础目录（相对于存储前缀）。 */
#define METADATA_BASE_DIRECTORY   "menu/metadata"
/** @brief 用于自制 (homebrew) ROM ID 的子目录（相对于元数据基础目录），按标题匹配。 */
#define HOMEBREW_ID_SUBDIRECTORY  "homebrew"

/**
 * @brief 解析 ROM 的元数据目录。
 *
 * 按 <base_directory>/<game_code[0]>/<game_code[1]>/<game_code[2]>/<game_code[3]> 构建路径
 * （每个字符一级目录），如果 4 字符目录不存在，则回退到 3 字符、不含区域的
 * 目录（例如用 N/G/E 代替 N/G/E/E），
 * 因为某些 ROM 的元数据仅提供不带区域字母的版本。
 *
 * 使用高级自制 ROM 头游戏 ID（xEDx）的 ROM 则按 ROM
 * 标题匹配，位于 "<base_directory>/homebrew/<title>" 下。
 *
 * @param storage_prefix 存储前缀（例如 "sd:/"）。
 * @param base_directory 相对于存储前缀的基础目录（例如 METADATA_BASE_DIRECTORY）。
 * @param game_code 4 字符游戏代码。
 * @param rom_title ROM 的标题；仅对自制 ID 读取（否则可为 NULL）。
 * @param used_region_code 可选（可为 NULL）。如果使用了完整的 4 字符、
 *                         包含区域的目录则设为 true；如果使用了无区域
 *                         回退目录（或自制标题目录）则设为 false。
 * @return 指向解析所得目录的新分配 path_t*。调用者必须对其调用 path_free()。
 */
path_t *rom_info_resolve_metadata_directory (const char *storage_prefix, const char *base_directory,
                                             const char *game_code, const char *rom_title,
                                             bool *used_region_code);

/** @brief ROM 错误枚举。 */
typedef enum {
    ROM_OK,                /**< 无错误 */
    ROM_ERR_LOAD_IO,       /**< 加载 I/O 错误 */
    ROM_ERR_SAVE_IO,       /**< 保存 I/O 错误 */
    ROM_ERR_NO_FILE,       /**< 无文件错误 */
} rom_err_t;

/** @brief ROM 字节序枚举。 */
typedef enum {
    ENDIANNESS_BIG,        /**< 大端序 */
    ENDIANNESS_LITTLE,     /**< 小端序 */
    ENDIANNESS_BYTE_SWAP,  /**< 字节交换端序 */
} rom_endianness_t;

/** @brief ROM 媒体类型枚举。 */
typedef enum {
    N64_CART = 'N',                /**< 独立卡带程序 */
    N64_DISK  = 'D',               /**< 独立磁盘驱动器程序 */
    N64_CART_EXPANDABLE = 'C',     /**< 可使用额外磁盘驱动器程序的卡带程序 */
    N64_DISK_EXPANDABLE = 'E',     /**< 可使用额外卡带程序的磁盘驱动器程序 */
    N64_ALECK64  = 'Z'             /**< Aleck64 程序 */
} rom_category_type_t;

/** @brief ROM 销售区域与语言类型枚举。 */
typedef enum {
    MARKET_JAPANESE_MULTI = 'A',   /**< 日语和“英语”语言 */
    MARKET_BRAZILIAN  = 'B',       /**< 巴西（葡萄牙语）语言 */
    MARKET_CHINESE = 'C',          /**< 中文 */
    MARKET_GERMAN = 'D',           /**< 德语 */
    MARKET_NORTH_AMERICA  = 'E',   /**< 北美“英语”语言 */
    MARKET_FRENCH = 'F',           /**< 法语 */
    MARKET_GATEWAY64_NTSC = 'G',   /**< NTSC Gateway 64 */
    MARKET_DUTCH = 'H',            /**< 荷兰语 */
    MARKET_ITALIAN = 'I',          /**< 意大利语 */
    MARKET_JAPANESE = 'J',         /**< 日语 */
    MARKET_KOREAN = 'K',           /**< 韩语 */
    MARKET_GATEWAY64_PAL = 'L',    /**< PAL Gateway 64 */
    MARKET_CANADIAN = 'N',         /**< 加拿大区域（英语和法语）语言 */
    MARKET_EUROPEAN_BASIC = 'P',   /**< 欧洲市场及语言（必须包含英语） */
    MARKET_SPANISH = 'S',          /**< 西班牙语 */
    MARKET_AUSTRALIAN = 'U',       /**< 澳大利亚（英语）语言 */
    MARKET_SCANDINAVIAN = 'W',     /**< 斯堪的纳维亚（瑞典语、挪威语、芬兰语等）语言 */
    MARKET_OTHER_X = 'X',          /**< 未定义区域及待定语言 */
    MARKET_OTHER_Y = 'Y',          /**< 欧洲区域及语言 */
    MARKET_OTHER_Z = 'Z'           /**< 未定义区域及待定语言 */
} rom_destination_type_t;

/** @brief ROM CIC 类型枚举。 */
typedef enum {
    ROM_CIC_TYPE_UNKNOWN = 0,       /**< 未检测到已知 CIC 类型 */
    ROM_CIC_TYPE_5101 = 5101,       /**< Aleck64 CIC-5101 */
    ROM_CIC_TYPE_5167 = 5167,       /**< 64DD ROM 转换 CIC-5167 */
    ROM_CIC_TYPE_6101 = 6101,       /**< NTSC CIC-6101 */
    ROM_CIC_TYPE_7102 = 7102,       /**< PAL CIC-7102 */
    ROM_CIC_TYPE_x102 = 6102,       /**< NTSC CIC-6102 / PAL CIC-7101 */
    ROM_CIC_TYPE_x103 = 6103,       /**< NTSC CIC-6103 / PAL CIC-7103 */
    ROM_CIC_TYPE_x105 = 6105,       /**< NTSC CIC-6105 / PAL CIC-7105 */
    ROM_CIC_TYPE_x106 = 6106,       /**< NTSC CIC-6106 / PAL CIC-7106 */
    ROM_CIC_TYPE_8301 = 8301,       /**< NDDJ0 64DD IPL */
    ROM_CIC_TYPE_8302 = 8302,       /**< NDDJ1 64DD IPL */
    ROM_CIC_TYPE_8303 = 8303,       /**< NDDJ2 64DD IPL */
    ROM_CIC_TYPE_8401 = 8401,       /**< NDXJ0 64DD IPL */
    ROM_CIC_TYPE_8501 = 8501,       /**< NDDE0 64DD IPL */
    ROM_CIC_TYPE_AUTOMATIC = -1,    /**< 根据 IPL3 推测 CIC */
} rom_cic_type_t;

/** @brief ROM 存档类型枚举。 */
typedef enum {
    SAVE_TYPE_NONE = 0,             /**< 无预期存档类型 */
    SAVE_TYPE_EEPROM_4KBIT = 1,     /**< EEPROM 4Kbit */
    SAVE_TYPE_EEPROM_16KBIT = 2,    /**< EEPROM 16Kbit */
    SAVE_TYPE_SRAM_256KBIT = 3,     /**< SRAM 256Kbit */
    SAVE_TYPE_SRAM_BANKED = 4,      /**< SRAM 分体 */
    SAVE_TYPE_SRAM_1MBIT = 5,       /**< SRAM 1Mbit */
    SAVE_TYPE_FLASHRAM_1MBIT = 6,   /**< FlashRAM 1Mbit */
    SAVE_TYPE_FLASHRAM_PKST2 = 7,   /**< FlashRAM PKST2 */
    SAVE_TYPE_AUTOMATIC = -1,       /**< 自动检测存档类型 */
} rom_save_type_t;

/** @brief ROM 电视制式类型枚举。 */
typedef enum {
    ROM_TV_TYPE_PAL = 0,            /**< PAL 电视制式 */
    ROM_TV_TYPE_NTSC = 1,           /**< NTSC 电视制式 */
    ROM_TV_TYPE_MPAL = 2,           /**< MPAL 电视制式 */
    ROM_TV_TYPE_UNKNOWN = 3,        /**< 未知电视制式 */
    ROM_TV_TYPE_AUTOMATIC = -1,     /**< 自动检测电视制式 */
} rom_tv_type_t;

/** @brief ROM 内存需求枚举。 */
typedef enum {
    EXPANSION_PAK_UNSPECIFIED,      /**< 未指定使用 4-8MB 内存 */
    EXPANSION_PAK_UNUSED,           /**< 仅使用 4MB 内存 */
    EXPANSION_PAK_RECOMMENDED,      /**< 建议使用 8MB 内存 */
    EXPANSION_PAK_REQUIRED,         /**< 需要 8MB 内存 */
    EXPANSION_PAK_FAULTY,           /**< 使用 8MB 内存时异常 */
} rom_expansion_pak_t;

/** @brief ROM 信息结构体。 */
typedef struct {
    rom_endianness_t endianness;    /**< 文件字节序 */
    float clock_rate;               /**< ROM 头中定义的时钟频率 */
    int32_t boot_address;          /**< ROM 头中定义的启动地址 */

    struct {
        uint8_t version;            /**< ROM 头中定义的 SDK 版本 */
        char revision;              /**< ROM 头中定义的 SDK 修订号 */
    } libultra;

    int64_t check_code;            /**< ROM 头中定义的校验码 */
    bool check_code_from_content;  /**< 头部校验码为零：此校验码根据 ROM 内容计算得出 */
    bool libdragon;                /**< 启动代码为 libdragon 的（其横幅位于 IPL3 中） */
    bool libdragon_old;            /**< libdragon 在其自有启动代码之前的入口代码（2010-2023）：零售版启动代码，游戏在启动时复制自己的向量，因此该例程无法随行 */
    bool libdragon_handoff;        /**< libdragon 的启动代码在该例程预期之处将控制权交给游戏（恰好找到一次）；否则该例程不介入 */
    char title[20];                 /**< ROM 头中定义的标题 */

    union {
        char game_code[4];          /**< ROM 头中定义的游戏代码 */
        struct {
            rom_category_type_t category_code : 8; /**< 游戏媒体类型 */
            char unique_code[2];                   /**< 游戏唯一标识符 */
            rom_destination_type_t destination_code : 8; /**< 游戏区域和/或市场 */
        };
    };

    uint8_t version;                /**< ROM 头中定义的 ROM 版本 */
    rom_cic_type_t cic_type;        /**< ROM 所需的 CIC 类型 */
    rom_save_type_t save_type;      /**< ROM 所需的存档类型 */
    rom_tv_type_t tv_type;          /**< ROM 所需的电视制式 */
    bool database_match;            /**< ROM 头是否匹配内置数据库 */

    struct {
        bool cic;                   /**< 覆盖 CIC 类型 */
        rom_cic_type_t cic_type;    /**< CIC 类型 */
        bool save;                  /**< 覆盖存档类型 */
        rom_save_type_t save_type;  /**< 存档类型 */
        bool tv;                    /**< 覆盖电视制式 */
        rom_tv_type_t tv_type;      /**< 电视制式 */
    } boot_override;                /**< 在 ROM 启动期间覆盖自动检测的 CIC/存档/电视制式类型 */

    struct {
        bool controller_pak;        /**< 支持手柄记忆卡 */
        bool rumble_pak;            /**< 支持震动包 */
        bool transfer_pak;          /**< 支持传输包 */
        bool voice_recognition_unit; /**< 支持语音识别单元 */
        bool real_time_clock;       /**< 支持实时时钟 */
        bool region_free;           /**< 自制 ROM 配置为无区域限制 */
        bool disk_conversion;       /**< 支持磁盘转换 */
        bool combo_rom_disk_game;   /**< 支持 ROM/磁盘组合游戏 */
        rom_expansion_pak_t expansion_pak; /**< 扩展包需求 */
    } features;                     /**< 支持 ROM 的外设 */

    struct {
        bool cheats_enabled;        /**< 已启用金手指 */
        bool savestates_enabled;    /**< SC64SS：已启用存档状态（默认关闭：使用槽位文件） */
        uint8_t savestates_spare;   /**< SC64SS：卡上在最后一个已用槽位之前保留的空槽位数量（除非 ini 另有说明，否则为 6；列表会随填充而增长） */
        bool vpak_enabled;          /**< SC64SS：虚拟手柄记忆卡（对数据库中的记忆卡用户默认开启） */
        uint8_t vpak_port;          /**< SC64SS：启动时它所在的端口，1..4（默认为 1；面板可将其移动） */
        bool hook_borrowed;         /**< SC64SS：借用 RAM 引擎（默认）；false = 常驻钩子，即慢动作选项（槽位与文件共用同一布局，因此可自由切换） */
        bool watch_reads;           /**< SC64SS：引擎的观察点也覆盖对 0x180 处向量的读取（默认开启；内置列表和 ini 中的 watch_reads=0 可为自身对该向量的读取不得被重定向的游戏关闭此项） */
        bool patches_enabled;       /**< 已启用补丁 */
        bool clear_rdram_enabled;   /**< 启动前将 RDRAM 清零（针对 BSS 初始化不完整 ROM 的变通方案） */
        char hotkey_save[32];       /**< SC64SS：此 ROM 自己的快速保存按键（"L+R+Up"；为空：使用菜单设置） */
        char hotkey_load[32];       /**< SC64SS：……快速读取 */
        char hotkey_panel[32];      /**< SC64SS：……即时存档面板 */
        char hotkey_step[32];       /**< SC64SS：……逐帧步进按键 */
        int hotkey_set[5];          /**< SC64SS：每个自有快捷键的全局设置计数（保存、读取、面板、逐帧、截图） */
        char screenshot_button[32]; /**< SC64SS：截图按键（为空：无） */
    } settings;                     /**< ROM 设置 */

    struct {
        char *name;                 /**< 游戏发行名称 */
        char *author;               /**< 游戏作者或开发者 */
        char *release_date;         /**< 游戏发行日期 */
        char *osi_license;          /**< 游戏 OSI 许可证类型 */
        char *website;              /**< 游戏官方网站 URL */
        uint32_t age_rating;        /**< 游戏最低年龄分级 */
        uint32_t num_players;       /**< 支持的玩家数量 */
        char *short_description;    /**< 游戏简短描述 */
        char *long_description_fn;  /**< 游戏详细描述文件名 */
        char *metadata_zip_path;    /**< 包含元数据图片的 ZIP（如果有） */
        char *boxart[6];            /**< 规范定义的封面文件名：前、后、上、下、左、右 */
        char *cartart[2];           /**< 规范定义的封面文件名：前、后 */
        char *screenshots[ROM_METADATA_MAX_SCREENSHOTS]; /**< 规范定义的截图文件名 */
        uint8_t screenshot_count;   /**< 截图文件名的数量 */
        bool size_limit_exceeded;   /**< 由于 metadata.ini 超出大小上限，元数据已被跳过 */
    } meta;                         /**< ROM 元数据 */
} rom_info_t;

/** 从关联的 ZIP 中提取元数据图片到堆缓冲区。 */
bool rom_info_extract_metadata_image(const rom_info_t *rom_info, const char *filename,
                                     uint8_t **data, size_t *size);

/** 检查指定的内嵌 ZIP 条目中哪些是受支持的 PNG/JPEG 图片。 */
bool rom_info_metadata_images_supported(const rom_info_t *rom_info,
                                        const char *const *filenames, size_t count,
                                        bool *supported);

/** @brief 嵌入在 ROM 的 ROM-Pak 目录中的 libdragon SDK 版本信息（如果存在）。 */
typedef struct {
    bool found;             /**< 如果找到了 "libdragon.version" ROM-Pak 条目则为 true */
    char branch[32];        /**< 构建 SDK 所用的 Git 分支名 */
    char hash[16];          /**< 短 git 提交哈希 */
    char commit_date[32];   /**< Git 提交日期 */
    bool dirty;             /**< 如果构建时 SDK 工作树有未提交的更改则为 true */
} rom_libdragon_version_t;

/**
 * @brief 读取嵌入在 ROM 文件 ROM-Pak 中的 libdragon SDK 版本（如果存在）。
 *
 * libdragon 会在 ROM-Pak 目录中嵌入一个小的 "libdragon.version" 条目（与用于嵌入
 * 文件系统/符号/调试信息的机制相同），可直接从磁盘上的
 * ROM 文件中定位，无需执行它。
 *
 * @param rom_path ROM 文件的路径。
 * @param version 输出：填充版本信息；如果未找到 "libdragon.version"
 *                条目（例如较旧的 libdragon 构建，
 *                或根本不是用 libdragon 构建的 ROM），则 version->found 为 false。
 * @return 如果 ROM 文件可以打开并读取则为 true，I/O 错误则为 false。
 */
bool rom_info_read_libdragon_version(path_t *rom_path, rom_libdragon_version_t *version);

/**
 * @brief 获取 ROM 的 CIC 种子。
 * 
 * @param rom_info ROM 信息结构体指针
 * @param seed 种子值指针
 * @return 成功返回 true，否则返回 false
 */
bool rom_info_get_cic_seed(rom_info_t *rom_info, uint8_t *seed);

/**
 * @brief 从文件加载 ROM 信息。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_load(path_t *path, rom_info_t *rom_info);

/**
 * @brief 获取 ROM 的 CIC 类型。
 * 
 * @param rom_info ROM 信息结构体指针
 * @return rom_cic_type_t CIC 类型
 */
rom_cic_type_t rom_info_get_cic_type(rom_info_t *rom_info);

/**
 * @brief 覆盖 ROM 的 CIC 类型。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param cic_type 要覆盖的 CIC 类型
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_override_cic_type(path_t *path, rom_info_t *rom_info, rom_cic_type_t cic_type);

/**
 * @brief 获取 ROM 的存档类型。
 * 
 * @param rom_info ROM 信息结构体指针
 * @return rom_save_type_t 存档类型
 */
rom_save_type_t rom_info_get_save_type(rom_info_t *rom_info);

/**
 * @brief 覆盖 ROM 的存档类型。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param save_type 要覆盖的存档类型
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_override_save_type(path_t *path, rom_info_t *rom_info, rom_save_type_t save_type);

/**
 * @brief 获取 ROM 的电视制式。
 * 
 * @param rom_info ROM 信息结构体指针
 * @return rom_tv_type_t 电视制式
 */
rom_tv_type_t rom_info_get_tv_type(rom_info_t *rom_info);

/**
 * `@brief` 释放 ROM 信息结构体中动态分配的元数据字段。
 * 
 * `@param` rom_info ROM 信息结构体指针
 * `@note` 仅释放 meta 结构体字段，不释放 rom_info_t 本身
 */
void rom_info_free_meta(rom_info_t *rom_info);

/** 从烧录卡当前 ROM 刷新自动检测的头部信息，同时保留已加载的配置覆盖。 */
rom_err_t rom_info_refresh_from_flashcart(rom_info_t *rom_info);

/** 加载 ROM 补丁文件对应的启动覆盖项。 */
rom_err_t rom_config_load_patch_overrides(path_t *patch_path, rom_info_t *rom_info);
rom_err_t rom_config_patch_setting_set_clear_rdram(path_t *path, bool enabled);
rom_err_t rom_config_save_effective_patch_overrides(path_t *rom_path, rom_info_t *rom_info);
bool rom_info_needs_exported_config(const rom_info_t *rom_info);

/**
 * @brief 覆盖 ROM 的电视制式。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param tv_type 要覆盖的电视制式
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_override_tv_type(path_t *path, rom_info_t *rom_info, rom_tv_type_t tv_type);

/**
 * @brief 设置 ROM 的金手指选项。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param enabled true 启用金手指，false 禁用
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_setting_set_cheats (path_t *path, rom_info_t *rom_info, bool enabled);

/**
 * @brief SC64SS：设置 ROM 的存档状态选项。
 *
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param enabled true 以存档状态钩子启动 ROM，false 禁用
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_setting_set_savestates (path_t *path, rom_info_t *rom_info, bool enabled);
rom_err_t rom_config_setting_set_savestates_spare (path_t *path, rom_info_t *rom_info, int spare);

/**
 * @brief SC64SS：设置 ROM 的虚拟手柄记忆卡选项。
 */
rom_err_t rom_config_setting_set_vpak (path_t *path, rom_info_t *rom_info, bool enabled);
rom_err_t rom_config_setting_set_vpak_port (path_t *path, rom_info_t *rom_info, int port);
rom_err_t rom_config_setting_set_hook_borrowed (path_t *path, rom_info_t *rom_info, bool enabled);

/** @brief SC64SS：ROM 的 ini 中的文本设置（NULL 或空字符串会删除该键） */
rom_err_t rom_config_setting_set_text (path_t *path, const char *id, const char *value);

/** SC64SS：快捷键。掩码使用手柄自身的位序（A 0x8000 ... C-Right 0x0001）；
 * 文本形式以 "+" 连接按键名："L+R+Up"。 */
#define SC64SS_KEY_DEFAULT_SAVE   "L+R+Up"
#define SC64SS_KEY_DEFAULT_LOAD   "L+R+Down"
#define SC64SS_KEY_DEFAULT_PANEL  "R+Z+Start"
#define SC64SS_KEY_DEFAULT_STEP   "L"
uint16_t sc64ss_keys_parse (const char *text);
/** SC64SS：游戏自己的快捷键在内容非空且设置时间不早于
 *  菜单最后一次为该快捷键设置全局值时才算数 */
static inline bool sc64ss_key_own (const char *rom_text, int rom_set, int menu_set) {
    return rom_text[0] && (rom_set >= menu_set);
}
char *sc64ss_keys_text (uint16_t mask, char *buf, size_t len);

/**
 * @brief 设置启动此 ROM 之前是否将 RDRAM 清零。
 *
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param enabled true 启动前清零 RDRAM，false 跳过
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_setting_set_clear_rdram (path_t *path, rom_info_t *rom_info, bool enabled);

#ifdef FEATURE_PATCHER_GUI_ENABLED
/**
 * @brief 设置 ROM 的补丁器选项。
 * 
 * @param path 路径结构体指针
 * @param rom_info ROM 信息结构体指针
 * @param enabled true 启用金手指，false 禁用
 * @return rom_err_t 错误码
 */
rom_err_t rom_config_setting_set_patches (path_t *path, rom_info_t *rom_info, bool enabled);
#endif // FEATURE_PATCHER_GUI_ENABLED

#endif // ROM_INFO_H__
