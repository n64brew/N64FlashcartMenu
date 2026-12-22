/* 由 src/boot/hook/build.sh 自动生成，请勿编辑。 */
#ifndef HOOK_BLOB_H__
#define HOOK_BLOB_H__

#include <stdint.h>

#define SC64SS_HOOK_ADDRESS (0x807D0000UL)
#define SC64SS_HOOK_DEV (0)
#define SC64SS_HOOK_CFG_OFFSET (0x1B7E0UL)   /* blob 中 hook_cfg 的偏移 */
#define SC64SS_HOOK_CFG_MAGIC (0x43464731UL)
#define SC64SS_HOOK_CFG_WORDS (48)

/* 与 hook.c 共用的卡带 SDRAM 布局 */
#define SC64SS_HOOK_STAGING_PI (0x13F60000UL)   /* hook 暂存副本的卡带 PI 地址（128 KiB） */
#define SC64SS_FRAME_STASH_PI (0x13E20000UL)   /* 画面暂存区的卡带 PI 地址 */
#define SC64SS_FRAME_STASH_LEN (0x140000UL)   /* 画面暂存区大小 */
#define SC64SS_STATE_SLOT_LEN (0x7C8000UL)   /* 卡带 SDRAM 中单个存档槽的步长 */
#define SC64SS_STATE_HDR_OFF (0x0UL)   /* 槽位/SD 文件中的存档头部偏移 */
#define SC64SS_STATE_THUMB_OFF (0x1000UL)   /* 槽位/SD 文件中的缩略图偏移 */
#define SC64SS_SD_TABLE_OFF (0x7C7000UL)   /* 槽位中 SD 文件扇区表的偏移（由菜单写入） */
#define SC64SS_SD_FILE_SECTORS (0x3E30UL)   /* 普通模式存档文件的扇区数（头部 + 镜像） */
#define SC64SS_STATE_IMAGE_OFF (0x4000UL)   /* 槽位/SD 文件中 RAM 镜像的偏移 */
#define SC64SS_SD_RUNS_MAX (0x40UL)   /* 运行表容量 */
#define SC64SS_SD_RUNS_MAGIC (0x53445231UL)   /* 运行表标记“SDR1” */
#define SC64SS_SLOTS_MAX (0x8UL)   /* 槽位表容量 */
#define SC64SS_VPAK_PI (0x13FB0000UL)   /* 虚拟 Controller Pak 镜像的卡带 PI 地址（运行表紧随其后） */
#define SC64SS_VPAK_LEN (0x8000UL)   /* 虚拟记忆卡镜像大小 */
#define SC64SS_VPAK_CRC_PI (0x13FA3000UL)   /* 记忆卡分块 CRC 表（每块一个字，由菜单启动时计算） */
#define SC64SS_VPAK_CTL_PI (0x13FB9000UL)   /* 借用模式记忆卡控制块（菜单先写入“VPK1”标记，再清零其余内容） */
#define SC64SS_MONITOR_PI (0x13FBA000UL)   /* 借用模式监视器的卡带 PI 地址（原位运行） */
#define SC64SS_MONITOR_LEN (0x4000UL)   /* 监视器预留空间大小 */
#define SC64SS_STASH_PI (0x13FC0000UL)   /* 借用模式 hook 所在区域暂存区的卡带 PI 地址 */
#define SC64SS_STASH_LEN (0x20000UL)   /* 暂存区大小 */
#define SC64SS_CTX_PI (0x13FBE000UL)   /* 借用模式下监视器使用的已加载存档 CPU 上下文 */
#define SC64SS_STATE_SLOT_LEN_B (0x810000UL)   /* 借用模式单个存档槽的步长 */
#define SC64SS_STATE_IMAGE_LEN_B (0x800000UL)   /* 借用模式 RAM 镜像大小（全部 8 MiB） */
#define SC64SS_SD_TABLE_OFF_B (0x80F000UL)   /* 借用模式槽位内运行表的偏移 */
#define SC64SS_SD_FILE_SECTORS_B (0x4030UL)   /* 借用模式存档文件扇区数 */
#define SC64SS_SHOT_TABLE_PI (0x13F80000UL)   /* 截图文件运行表 */
#define SC64SS_SHOT_HDR_PI (0x13F81000UL)   /* 截图文件头部块（4 KiB） */
#define SC64SS_SHOT_HDR_SECTORS (0x8UL)   /* 头部块扇区数 */
#define SC64SS_SHOT_ENTRIES_MAX (0x1FCUL)   /* 头部块可记录的截图数量 */
#define SC64SS_SD_MAGIC_SHOT (0x53484354UL)   /* 新截图文件标记“SHFR” */
#define SC64SS_SLOT_MAPS_PI (0x13F82000UL)   /* 存储卡槽扇区映射表（菜单启动时写入） */
#define SC64SS_SLOT_MAPS_LEN (0xE000UL)   /* 映射表大小 */
#define SC64SS_SLOT_INDEX_PI (0x13F91000UL)   /* 存储卡槽索引（菜单启动时写入） */
#define SC64SS_SLOT_SCRATCH_PI (0x13F92000UL)   /* 供面板读取文件头部的暂存区（16 KiB） */
#define SC64SS_CARD_SLOTS_MAX (0x100UL)   /* 游戏可列出的最大存储卡槽数 */
#define SC64SS_CN_FONT_PI (0x13F96000UL)   /* 生成的面板中文字库在卡带 SDRAM 中的地址 */
#define SC64SS_CD_STAGING_PI (0x14000000UL)   /* 卡带直连模式：卡带闪存中的暂存副本（块 0） */
#define SC64SS_CD_MAPS_PI (0x14020000UL)   /* 卡带直连模式：闪存中的槽位映射表（块 1） */
#define SC64SS_CD_SHOT_TABLE_PI (0x1402E000UL)   /* 卡带直连模式：闪存中的截图文件运行表 */
#define SC64SS_CD_INDEX_PI (0x1402F000UL)   /* 卡带直连模式：闪存中的初始槽位索引 */
#define SC64SS_CD_SHOT_HDR_PI (0x14030000UL)   /* 卡带直连模式：闪存中的初始截图头部 */
#define SC64SS_CD_SCRATCH_TABLE_PI (0x14031000UL)   /* 卡带直连模式：闪存中的 FreeCam 临时文件运行表 */
#define SC64SS_CD_SCRATCH_N (0xFFFFUL)   /* 卡带直连模式：临时文件的标记槽位编号 */
#define SC64SS_CD_CN_FONT_PI (0x14034000UL)   /* 卡带直连模式下，扩展闪存暂存区中的面板中文字库地址 */
#define SC64SS_CD_MONITOR_PI (0x14038000UL)   /* 卡带借用模式：闪存中的监视器驻留区（16 KiB） */
#define SC64SS_CD_STASH_INFO_PI (0x14032000UL)   /* 卡带借用模式：“STSH”、暂存文件首扇区及扇区数 */
#define SC64SS_CD_CTX_PI (0x1FFE0500UL)   /* 卡带借用模式：数据缓冲区中的读档收尾上下文 */
#define SC64SS_CD_CFG_MIRROR_PI (0x1FFE0E00UL)   /* 卡带直连模式：数据缓冲区中的配置镜像（192 字节，其后为标志字） */
#define SC64SS_HOOK_STAGING_LEN (0x20000UL)
#define SC64SS_HOOK64_CFG_OFFSET (0x133B0UL)   /* 卡带直连 blob 中 hook_cfg 的偏移 */
#define SC64SS_HOOK64_PRESENT (1)   /* 1 表示已将卡带直连 blob 编入菜单 */

extern const uint32_t sc64ss_hook64_blob[];
extern const uint32_t sc64ss_hook64_blob_size;
#define SC64SS_HOOK64_CB_PRESENT (1)   /* 1 表示已包含卡带借用监视器和片段 */
extern const uint32_t sc64ss_monitor64_blob[];
extern const uint32_t sc64ss_monitor64_blob_size;
extern const uint32_t sc64ss_lowpage64_0f0[];
extern const uint32_t sc64ss_lowpage64_0f0_words;
extern const uint32_t sc64ss_lowpage64_110[];
extern const uint32_t sc64ss_lowpage64_110_words;
extern const uint32_t sc64ss_lowpage64_130[];
extern const uint32_t sc64ss_lowpage64_130_words;
extern const uint32_t sc64ss_lowpage64_1dc[];
extern const uint32_t sc64ss_lowpage64_1dc_words;
extern const uint32_t sc64ss_lowpage64_360[];
extern const uint32_t sc64ss_lowpage64_360_words;
#define SC64SS_HOOK64_ALT_PRESENT (1)   /* 1 表示已包含备用向量页布局（引擎位于 0x360，门控位于 0x200） */
extern const uint32_t sc64ss_monitor64b_blob[];
extern const uint32_t sc64ss_monitor64b_blob_size;
extern const uint32_t sc64ss_lowpage64b_0f0[];
extern const uint32_t sc64ss_lowpage64b_0f0_words;
extern const uint32_t sc64ss_lowpage64b_110[];
extern const uint32_t sc64ss_lowpage64b_110_words;
extern const uint32_t sc64ss_lowpage64b_130[];
extern const uint32_t sc64ss_lowpage64b_130_words;
extern const uint32_t sc64ss_lowpage64b_1dc[];
extern const uint32_t sc64ss_lowpage64b_1dc_words;
extern const uint32_t sc64ss_lowpage64b_200[];
extern const uint32_t sc64ss_lowpage64b_200_words;
extern const uint32_t sc64ss_lowpage64b_3c0[];
extern const uint32_t sc64ss_lowpage64b_3c0_words;

extern const uint32_t sc64ss_hook_blob[];
extern const uint32_t sc64ss_hook_blob_size;

/* 借用 RAM 模式（lowpage.S、monitor.S） */
#define SC64SS_LOWPAGE_0F0_ADDRESS (0x800000F0UL)
extern const uint32_t sc64ss_lowpage_0f0[];
extern const uint32_t sc64ss_lowpage_0f0_words;
#define SC64SS_LOWPAGE_110_ADDRESS (0x80000110UL)
extern const uint32_t sc64ss_lowpage_110[];
extern const uint32_t sc64ss_lowpage_110_words;
#define SC64SS_LOWPAGE_130_ADDRESS (0x80000130UL)
extern const uint32_t sc64ss_lowpage_130[];
extern const uint32_t sc64ss_lowpage_130_words;
#define SC64SS_LOWPAGE_1DC_ADDRESS (0x800001DCUL)
extern const uint32_t sc64ss_lowpage_1dc[];
extern const uint32_t sc64ss_lowpage_1dc_words;
#define SC64SS_LOWPAGE_360_ADDRESS (0x80000360UL)
extern const uint32_t sc64ss_lowpage_360[];
extern const uint32_t sc64ss_lowpage_360_words;
extern const uint32_t sc64ss_monitor_blob[];
extern const uint32_t sc64ss_monitor_blob_size;
extern const uint32_t sc64ss_monitor_hi_patch[];   /*（索引、数值）对：暂存区位于 0x2A8 的版本 */
extern const uint32_t sc64ss_monitor_hi_patch_pairs;

#endif
