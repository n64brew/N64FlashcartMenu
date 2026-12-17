/* 冻结帧的通用核心：遍历一帧的显示列表以处理其透视加载
 * 和颜色图像，并用摄像机数学重写这些矩阵。这里没有硬件，也没有
 * libc：内存通过 ff_mem 获取，因此同一份代码既能运行在主机（KSEG0）上，
 * 也能运行在宿主机测试中（状态文件的镜像）。所有运算均为整数：矩阵使用
 * RSP 自身的 16.16 定点数，中间结果为 64 位，因此该 blob 不需要浮点支持。
 * PC 端分析器包含参考遍历和摄像机实现；ff_host.c 在 PC 上编译此文件，
 * 并检查两者结果一致。 */
#ifndef FF_CORE_H
#define FF_CORE_H

#include <stdint.h>

typedef int32_t fx;              /* 16.16 定点数 */
#define FX_ONE 65536

#define FF_MAX_DISTINCT 16u      /* 一帧可能加载的不同投影矩阵（库中最多为 7 个） */
#define FF_MAX_CIMG     16u      /* 一帧中的 SETCIMG 命令 */
#define FF_MAX_RECT     48u      /* 为 HUD 层保留的 2D 矩形 */
#define FF_MAX_FOG      8u
#define FF_MAX_ORTHO    8u
#define FF_MAX_DEPTH    18u
#define FF_MAX_CMDS     200000u
#define FF_MAX_UNKNOWN  8u

#define FF_FAM_F3D      0u
#define FF_FAM_F3DEX2   1u
#define FF_FAM_F3DEX2CBFD 2u    /* Rare 的 F3DEX2 方言（Conker's Bad Fur Day）：0x10..0x1F 各绘制四个
                                 * 三角形，0xDD 切换光照模式（不加载微码）；
                                 * 遍历读取的所有内容都属于 F3DEX2。仅 FF_CBFD 构建。 */
#if defined(FF_HOST) || (defined(SC64SS_CARD_DIRECT) && SC64SS_CARD_DIRECT)
#define FF_CBFD 1
#else
#define FF_CBFD 0                /* 普通 blob 已满，且没有 64 MiB 游戏在其上运行 */
#endif

struct ff_mem {                  /* 该帧的 RAM：base = 指向物理地址 0 的指针，limit = 字节数 */
    const uint8_t *base;
    uint32_t limit;
    uint32_t deny_lo, deny_hi;   /* 该帧不得触碰的范围（hook 的驻留位置）；0,0 = 无 */
};

struct ff_cimg {
    uint32_t pc;                 /* SETCIMG 命令的物理地址 */
    uint32_t addr;               /* 它指定的颜色图像 */
    uint32_t w0;
    uint32_t seg_base;           /* 该地址解析所用的段基址（用于重新指向） */
};

struct ff_persp {                /* 一个不同的透视投影矩阵 */
    uint32_t addr;               /* 64 字节 Mtx 的物理地址 */
    uint32_t loads;              /* 有多少条加载命令引用它 */
    /* 分解因子（分析器的摄像机）：M = V * P_obl * s，均为 16.16 格式 */
    fx s, a, b, c, d, e, f;
    fx rot[3][3];                /* 视图旋转矩阵的各行 */
    fx t[3];
    int32_t near_i, far_i;       /* 以整数单位表示的平面（用于报告） */
    uint8_t ok;                  /* 已分解（刚性视图与透视） */
    uint8_t has_view;
};

struct ff_map {
    uint32_t family;
    uint32_t data_ptr;
    uint32_t commands, max_depth, anomalies, first_anomaly_pc, first_anomaly_op, ended;
    uint32_t seg[16];
    uint32_t n_persp_loads;      /* 见到的透视 LOAD 命令数 */
    uint32_t n_persp;            /* 不同矩阵的数量 */
    struct ff_persp persp[FF_MAX_DISTINCT];
    uint32_t n_cimg;
    struct ff_cimg cimg[FF_MAX_CIMG];
    uint32_t main_cimg;          /* 被最多 SETCIMG 指定的颜色图像（没有则为 0），不包含深度图像 */
    uint32_t n_zimg;
    uint32_t zimg[4];            /* SETZIMG 地址 */
    uint32_t scissor_h;          /* 见到的最大裁剪区底部：缓冲区的已用高度 */
    uint32_t n_ortho;            /* 正交/单位投影加载（2D 通道） */
    uint32_t n_proj_other;       /* 无法按已知形式分解的投影加载 */
    /* 用于各层：2D 矩形（该字集合的第 31 位 = 全屏填充，需保留清除
     * 操作）、雾效果字、不同的正交投影矩阵 */
    uint32_t n_rect;
    uint32_t rect_pc[FF_MAX_RECT];
    uint32_t rect_cimg[FF_MAX_RECT];   /* 每个矩形生效时的颜色图像 */
    uint32_t rect_dim[FF_MAX_RECT];    /* 其 width << 16 | height，单位为像素 */
    uint32_t n_fog;
    uint32_t fog_pc[FF_MAX_FOG];
    uint32_t n_orthom;
    uint32_t ortho_addr[FF_MAX_ORTHO];
    uint32_t used[8];            /* 该帧任务读取的每个 32 KiB RAM 块对应一位（共 8 MiB） */
};
#define FF_BLOCK 32768u

/* 将 [addr, addr+len) 标记为该帧的 */
void ff_mark(struct ff_map *m, uint32_t addr, uint32_t len);
/* 在 limit 以下最长的空闲区间内部（其中部）为 size 字节的缓冲区获取块对齐地址，
 * 没有足够长的区间时返回 0 */
uint32_t ff_spare(const struct ff_map *m, uint32_t size, uint32_t limit);

/* 各指令族的段表 DMEM 偏移（由分析器在库上得出） */
#define FF_SEGTAB_F3D    0x160u
#define FF_SEGTAB_F3DEX2 0x0F8u

/* 微码版本字符串指定的族：0/1，若没有则为 -1 */
int ff_family_of_string(const uint8_t *ucode_data, uint32_t len);

#if FF_CBFD
/* 当 `text`（物理地址）处的微码文本是 Rare 方言中的已知项时返回 1：没有版本
 * 字符串为其命名，而是由其前 3 KiB 的 CRC32 判定（分析器的 KNOWN_TEXT 表） */
int ff_cbfd_text(const struct ff_mem *mem, uint32_t text);
#endif

/* 按该指令族的编码遍历 data_ptr 处的列表；seg = 16 个初始段基址
 * （物理地址，可为 NULL）；填充 *m；遍历正常结束时返回 1 */
int ff_walk(const struct ff_mem *mem, uint32_t data_ptr, uint32_t family, const uint32_t *seg, struct ff_map *m);

/* 在 64 字节 Mtx 与 16.16 格式（行主序，与 RSP 乘法一致）之间相互转换 */
void ff_mtx_decode(const uint8_t *raw, fx out[4][4]);
void ff_mtx_encode(const fx in[4][4], uint8_t *raw);
/* 分解解码后的投影；是透视投影时返回 1 */
int ff_factor(const fx m[4][4], struct ff_persp *p);
/* 从分解因子重建矩阵，可带摄像机增量（或 NULL）和以整数单位表示的远平面
 * （0 = 使用游戏自身的值） */
void ff_rebuild(const struct ff_persp *p, const fx delta[4][4], int32_t far_units, fx zoom, fx out[4][4]);
/* 摄像机位于 pos（eye0 坐标，16.16）时的增量，先绕 y 轴偏航再绕其 x 轴俯仰
 * （角度为 16.16 弧度） */
void ff_delta(fx yaw, fx pitch, fx roll, const fx pos[3], fx out[4][4]);

fx ff_mul(fx a, fx b);
fx ff_div(fx a, fx b);
fx ff_sin(fx x);
fx ff_cos(fx x);
uint32_t ff_isqrt64(uint64_t v);

#endif
