/* 冻结画面的通用核心：遍历显示列表，查找透视矩阵加载和颜色图像，并通过相机运算改写矩阵。
 * 此处不访问硬件，也不依赖 libc：内存访问统一经由 ff_mem，因此主机测试和主机端工具都能复用；
 * 控制台使用 KSEG0，测试则使用存档文件中的内存镜像。所有运算均为整数：矩阵采用 RSP 的
 * 16.16 定点格式，中间值使用 64 位，因此 hook 无需浮点支持。PC 分析器包含参考遍历和相机实现；
 * ff_host.c 会在 PC 上编译此文件并检查两者结果是否一致。 */
#ifndef FF_CORE_H
#define FF_CORE_H

#include <stdint.h>

typedef int32_t fx;              /* 16.16 定点数 */
#define FX_ONE 65536

#define FF_MAX_DISTINCT 16u      /* 一帧最多记录的不同投影矩阵数（常见游戏最多为 7） */
#define FF_MAX_CIMG     16u      /* 一帧中的 SETCIMG 命令数 */
#define FF_MAX_RECT     48u      /* 为 HUD 图层保留的 2D 矩形数 */
#define FF_MAX_FOG      8u
#define FF_MAX_ORTHO    8u
#define FF_MAX_DEPTH    18u
#define FF_MAX_CMDS     200000u
#define FF_MAX_UNKNOWN  8u

#define FF_FAM_F3D      0u
#define FF_FAM_F3DEX2   1u
#define FF_FAM_F3DEX2CBFD 2u    /* Rare 的 F3DEX2 变体（《Conker's Bad Fur Day》）：0x10..0x1F 每条命令绘制
                                 * 四个三角形；0xDD 切换光照模式（不是加载微码）；遍历时读取的数据格式仍为 F3DEX2。
                                 * 仅 FF_CBFD 构建会启用。 */
#if defined(FF_HOST) || (defined(SC64SS_CARD_DIRECT) && SC64SS_CARD_DIRECT)
#define FF_CBFD 1
#else
#define FF_CBFD 0                /* 普通 hook 二进制空间已满，且不会用于 64 MiB 游戏 */
#endif

struct ff_mem {                  /* 画面对应的 RAM：base 指向物理地址 0，limit 为字节数 */
    const uint8_t *base;
    uint32_t limit;
    uint32_t deny_lo, deny_hi;   /* 画面不得访问的范围（hook 所在区）；0,0 表示无 */
};

struct ff_cimg {
    uint32_t pc;                 /* SETCIMG 命令的物理地址 */
    uint32_t addr;               /* 命令指定的颜色图像地址 */
    uint32_t w0;
    uint32_t seg_base;           /* 解析该地址时使用的段基址（用于重新指向） */
};

struct ff_persp {                /* 一个不同的透视投影矩阵 */
    uint32_t addr;               /* 64 字节 Mtx 的物理地址 */
    uint32_t loads;              /* 引用该矩阵的加载命令数 */
    /* 分解因子（分析器相机）：M = V * P_obl * s，均为 16.16 定点数 */
    fx s, a, b, c, d, e, f;
    fx rot[3][3];                /* 视图旋转矩阵的行 */
    fx t[3];
    int32_t near_i, far_i;       /* 以整数单位表示的近平面和远平面（用于报告） */
    uint8_t ok;                  /* 是否成功分解（刚性视图加透视投影） */
    uint8_t has_view;
};

struct ff_map {
    uint32_t family;
    uint32_t data_ptr;
    uint32_t commands, max_depth, anomalies, first_anomaly_pc, first_anomaly_op, ended;
    uint32_t seg[16];
    uint32_t n_persp_loads;      /* 检测到的透视矩阵 LOAD 命令数 */
    uint32_t n_persp;            /* 不同矩阵数 */
    struct ff_persp persp[FF_MAX_DISTINCT];
    uint32_t n_cimg;
    struct ff_cimg cimg[FF_MAX_CIMG];
    uint32_t main_cimg;          /* 最常被 SETCIMG 指定的颜色图像（没有则为 0；不计深度图像） */
    uint32_t n_zimg;
    uint32_t zimg[4];            /* SETZIMG addresses */
    uint32_t scissor_h;          /* 检测到的最大裁剪区域底边：缓冲区的使用高度 */
    uint32_t n_ortho;            /* 正交/单位投影加载数（2D 图层） */
    uint32_t n_proj_other;       /* 无法识别或分解的投影加载数 */
    /* 图层信息：2D 矩形（命令字第 31 位表示整屏填充，应保留为清屏）、雾效命令和不同的正交投影矩阵 */
    uint32_t n_rect;
    uint32_t rect_pc[FF_MAX_RECT];
    uint32_t rect_cimg[FF_MAX_RECT];   /* 每个矩形绘制时生效的颜色图像 */
    uint32_t rect_dim[FF_MAX_RECT];    /* 矩形宽度 << 16 | 高度（像素） */
    uint32_t n_fog;
    uint32_t fog_pc[FF_MAX_FOG];
    uint32_t n_orthom;
    uint32_t ortho_addr[FF_MAX_ORTHO];
    uint32_t used[8];            /* 每个 32 KiB RAM 块一位，标记画面任务读取的区域（共 8 MiB） */
};
#define FF_BLOCK 32768u

/* 将 [addr, addr+len) 标记为画面任务占用。 */
void ff_mark(struct ff_map *m, uint32_t addr, uint32_t len);
/* 在 limit 以下最长的连续空闲区域中间，为 size 字节缓冲区返回按块对齐的地址；
 * 空间不足时返回 0。 */
uint32_t ff_spare(const struct ff_map *m, uint32_t size, uint32_t limit);

/* 分别对应两类微码的段表 DMEM 偏移（由分析器扫描库文件得出）。 */
#define FF_SEGTAB_F3D    0x160u
#define FF_SEGTAB_F3DEX2 0x0F8u

/* 从微码版本字符串识别类别：0/1；无法识别时返回 -1。 */
int ff_family_of_string(const uint8_t *ucode_data, uint32_t len);

#if FF_CBFD
/* 当 text（物理地址）处的微码正文属于已知 Rare 变体时返回 1：没有版本字符串可识别，
 * 需通过前 3 KiB 的 CRC32 匹配（参见分析器的 KNOWN_TEXT 表）。 */
int ff_cbfd_text(const struct ff_mem *mem, uint32_t text);
#endif

/* 使用对应类别的编码遍历 data_ptr 处的列表；seg 为 16 个初始段基址（物理地址，可为 NULL）；
 * 填充 *m；遍历正常结束时返回 1。 */
int ff_walk(const struct ff_mem *mem, uint32_t data_ptr, uint32_t family, const uint32_t *seg, struct ff_map *m);

/* 将 64 字节 Mtx 转换为 16.16 定点数（按 RSP 矩阵乘法使用的行主序），以及反向转换。 */
void ff_mtx_decode(const uint8_t *raw, fx out[4][4]);
void ff_mtx_encode(const fx in[4][4], uint8_t *raw);
/* 分解已解码的投影矩阵；透视投影时返回 1。 */
int ff_factor(const fx m[4][4], struct ff_persp *p);
/* 根据分解因子和相机增量（或 NULL）重建矩阵；远平面以整数单位表示，0 表示沿用游戏设置。 */
void ff_rebuild(const struct ff_persp *p, const fx delta[4][4], int32_t far_units, fx zoom, fx out[4][4]);
/* 生成相机增量矩阵：相机位于 pos（视点坐标，16.16 定点数），先绕 y 轴偏航，再绕 x 轴俯仰；
 * 角度以 16.16 弧度表示。 */
void ff_delta(fx yaw, fx pitch, fx roll, const fx pos[3], fx out[4][4]);

fx ff_mul(fx a, fx b);
fx ff_div(fx a, fx b);
fx ff_sin(fx x);
fx ff_cos(fx x);
uint32_t ff_isqrt64(uint64_t v);

#endif
