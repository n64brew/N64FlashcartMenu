/**
 * @file boot_io.h
 * @brief 烧录卡启动 IO 定义
 * @ingroup boot
 */

#ifndef BOOT_IO_H__
#define BOOT_IO_H__

#include <stddef.h>
#include <stdint.h>

/**
 * @typedef io8_t
 * @brief 8 位易失 IO 类型。
 */
typedef volatile uint8_t io8_t;

/**
 * @typedef io32_t
 * @brief 32 位易失 IO 类型。
 */
typedef volatile uint32_t io32_t;

/**
 * @brief 将地址转换为对应的非缓存地址。
 * 
 * 此宏通过设置相应的位，将给定地址转换为非缓存地址。
 * 
 * @param address 待转换的地址。
 * @return 转换后的非缓存地址。
 */
#define UNCACHED(address)           ((typeof(address)) (((io32_t) (address)) | (0xA0000000UL)))

/**
 * @brief 存储器结构。
 * 
 * 此结构描述 SP（信号处理器）的存储器布局，包含数据存储器（DMEM）和指令存储器（IMEM）。
 */
typedef struct {
    io32_t DMEM[1024]; /**< DMEM：1024 个 32 位字。 */
    io32_t IMEM[1024]; /**< IMEM：1024 个 32 位字。 */
} sp_mem_t;

/**
 * @brief SP 存储器基址。
 */
#define SP_MEM_BASE                 (0x04000000UL)

/**
 * @brief SP 存储器结构指针。
 */
#define SP_MEM                      ((sp_mem_t *) SP_MEM_BASE)

/**
 * @brief SP 寄存器结构。
 * 
 * 此结构描述 SP（信号处理器）的寄存器。
 */
typedef struct {
    io32_t PADDR; /**< 物理地址寄存器。 */
    io32_t MADDR; /**< 存储器地址寄存器。 */
    io32_t RD_LEN; /**< 读取长度寄存器。 */
    io32_t WR_LEN; /**< 写入长度寄存器。 */
    io32_t SR; /**< 状态寄存器。 */
    io32_t DMA_FULL; /**< DMA 满标志寄存器。 */
    io32_t DMA_BUSY; /**< DMA 忙标志寄存器。 */
    io32_t SEMAPHORE; /**< 信号量寄存器。 */
    io32_t __reserved[0xFFF8];
    io32_t PC; /**< 程序计数器寄存器。 */
} sp_regs_t;

/**
 * @brief SP 寄存器基址。
 */
#define SP_BASE                     (0x04040000UL)

/**
 * @brief SP 寄存器结构指针。
 */
#define SP                          ((sp_regs_t *) SP_BASE)

#define SP_SR_HALT                  (1 << 0)
#define SP_SR_BROKE                 (1 << 1)
#define SP_SR_DMA_BUSY              (1 << 2)
#define SP_SR_DMA_FULL              (1 << 3)
#define SP_SR_IO_FULL               (1 << 4)
#define SP_SR_SSTEP                 (1 << 5)
#define SP_SR_INTR_BREAK            (1 << 6)
#define SP_SR_SIG0                  (1 << 7)
#define SP_SR_SIG1                  (1 << 8)
#define SP_SR_SIG2                  (1 << 9)
#define SP_SR_SIG3                  (1 << 10)
#define SP_SR_SIG4                  (1 << 11)
#define SP_SR_SIG5                  (1 << 12)
#define SP_SR_SIG6                  (1 << 13)
#define SP_SR_SIG7                  (1 << 14)
#define SP_SR_CLR_HALT              (1 << 0)
#define SP_SR_SET_HALT              (1 << 1)
#define SP_SR_CLR_BROKE             (1 << 2)
#define SP_SR_CLR_INTR              (1 << 3)
#define SP_SR_SET_INTR              (1 << 4)
#define SP_SR_CLR_SSTEP             (1 << 5)
#define SP_SR_SET_SSTEP             (1 << 6)
#define SP_SR_CLR_INTR_BREAK        (1 << 7)
#define SP_SR_SET_INTR_BREAK        (1 << 8)
#define SP_SR_CLR_SIG0              (1 << 9)
#define SP_SR_SET_SIG0              (1 << 10)
#define SP_SR_CLR_SIG1              (1 << 11)
#define SP_SR_SET_SIG1              (1 << 12)
#define SP_SR_CLR_SIG2              (1 << 13)
#define SP_SR_SET_SIG2              (1 << 14)
#define SP_SR_CLR_SIG3              (1 << 15)
#define SP_SR_SET_SIG3              (1 << 16)
#define SP_SR_CLR_SIG4              (1 << 17)
#define SP_SR_SET_SIG4              (1 << 18)
#define SP_SR_CLR_SIG5              (1 << 19)
#define SP_SR_SET_SIG5              (1 << 20)
#define SP_SR_CLR_SIG6              (1 << 21)
#define SP_SR_SET_SIG6              (1 << 22)
#define SP_SR_CLR_SIG7              (1 << 23)
#define SP_SR_SET_SIG7              (1 << 24)

/**
 * @brief DPC 寄存器结构。
 * 
 * 此结构描述 DPC（显示处理器）的寄存器。
 */
typedef struct {
    io32_t START; /**< 起始地址寄存器。 */
    io32_t END; /**< 结束地址寄存器。 */
    io32_t CURRENT; /**< 当前地址寄存器。 */
    io32_t SR; /**< 状态寄存器。 */
    io32_t CLOCK; /**< 时钟计数寄存器。 */
    io32_t BUF_BUSY; /**< 缓冲区忙标志寄存器。 */
    io32_t PIPE_BUSY; /**< 管线忙标志寄存器。 */
    io32_t TMEM; /**< 纹理存储器寄存器。 */
} dpc_regs_t;

#define DPC_BASE                    (0x04100000UL)
#define DPC                         ((dpc_regs_t *) DPC_BASE)

#define DPC_SR_XBUS_DMEM_DMA        (1 << 0)
#define DPC_SR_FREEZE               (1 << 1)
#define DPC_SR_FLUSH                (1 << 2)
#define DPC_SR_START_GCLK           (1 << 3)
#define DPC_SR_TMEM_BUSY            (1 << 4)
#define DPC_SR_PIPE_BUSY            (1 << 5)
#define DPC_SR_CMD_BUSY             (1 << 6)
#define DPC_SR_CBUF_READY           (1 << 7)
#define DPC_SR_DMA_BUSY             (1 << 8)
#define DPC_SR_END_VALID            (1 << 9)
#define DPC_SR_START_VALID          (1 << 10)
#define DPC_SR_CLR_XBUS_DMEM_DMA    (1 << 0)
#define DPC_SR_SET_XBUS_DMEM_DMA    (1 << 1)
#define DPC_SR_CLR_FREEZE           (1 << 2)
#define DPC_SR_SET_FREEZE           (1 << 3)
#define DPC_SR_CLR_FLUSH            (1 << 4)
#define DPC_SR_SET_FLUSH            (1 << 5)
#define DPC_SR_CLR_TMEM_CTR         (1 << 6)
#define DPC_SR_CLR_PIPE_CTR         (1 << 7)
#define DPC_SR_CLR_CMD_CTR          (1 << 8)
#define DPC_SR_CLR_CLOCK_CTR        (1 << 9)

/**
 * @brief 视频接口寄存器结构。
 * 
 * 此结构描述视频接口（VI）的寄存器。
 */
typedef struct {
    io32_t CR; /**< 控制寄存器。 */
    io32_t MADDR; /**< 存储器地址寄存器。 */
    io32_t H_WIDTH; /**< 水平宽度寄存器。 */
    io32_t V_INTR; /**< 垂直中断寄存器。 */
    io32_t CURR_LINE; /**< 当前扫描行寄存器。 */
    io32_t TIMING; /**< 时序寄存器。 */
    io32_t V_SYNC; /**< 垂直同步寄存器。 */
    io32_t H_SYNC; /**< 水平同步寄存器。 */
    io32_t H_SYNC_LEAP; /**< 水平同步跳跃寄存器。 */
    io32_t H_LIMITS; /**< 水平边界寄存器。 */
    io32_t V_LIMITS; /**< 垂直边界寄存器。 */
    io32_t COLOR_BURST; /**< 色彩突发寄存器。 */
    io32_t H_SCALE; /**< 水平缩放寄存器。 */
    io32_t V_SCALE; /**< 垂直缩放寄存器。 */
} vi_regs_t;

#define VI_BASE                     (0x04400000UL)
#define VI                          ((vi_regs_t *) VI_BASE)

#define VI_CR_TYPE_16               (2 << 0)
#define VI_CR_TYPE_32               (3 << 0)
#define VI_CR_GAMMA_DITHER_ON       (1 << 2)
#define VI_CR_GAMMA_ON              (1 << 3)
#define VI_CR_DIVOT_ON              (1 << 4)
#define VI_CR_SERRATE_ON            (1 << 6)
#define VI_CR_ANTIALIAS_0           (1 << 8)
#define VI_CR_ANTIALIAS_1           (1 << 9)
#define VI_CR_PIXEL_ADVANCE_0       (1 << 12)
#define VI_CR_PIXEL_ADVANCE_1       (1 << 13)
#define VI_CR_PIXEL_ADVANCE_2       (1 << 14)
#define VI_CR_PIXEL_ADVANCE_3       (1 << 15)
#define VI_CR_DITHER_FILTER_ON      (1 << 16)

#define VI_CURR_LINE_FIELD          (1 << 0)

/**
 * @brief 音频接口寄存器结构。
 * 
 * 此结构描述音频接口（AI）的寄存器。
 */
typedef struct {
    io32_t MADDR; /**< 存储器地址寄存器。 */
    io32_t LEN; /**< 数据长度（字节）。 */
    io32_t CR; /**< 控制寄存器。 */
    io32_t SR; /**< 状态寄存器。 */
    io32_t DACRATE; /**< DAC 采样率寄存器。 */
    io32_t BITRATE; /**< 位速率寄存器。 */
} ai_regs_t;

#define AI_BASE                     (0x04500000UL)
#define AI                          ((ai_regs_t *) AI_BASE)

#define AI_SR_DMA_BUSY              (1 << 30)
#define AI_SR_FIFO_FULL             (1 << 31)
#define AI_CR_DMA_ON                (1 << 0)

/**
 * @brief 外设接口寄存器结构。
 * 
 * 此结构描述外设接口（PI）的寄存器。
 */
typedef struct {
    io32_t MADDR; /**< 存储器地址寄存器。 */
    io32_t PADDR; /**< 卡带地址寄存器。 */
    io32_t RDMA; /**< 读取 DMA 长度寄存器。 */
    io32_t WDMA; /**< 写入 DMA 长度寄存器。 */
    io32_t SR; /**< 状态寄存器。 */
    struct {
        io32_t LAT; /**< 锁存时间。 */
        io32_t PWD; /**< 脉冲宽度。 */
        io32_t PGS; /**< 页面大小。 */
        io32_t RLS; /**< 释放时间。 */
    } DOM[2]; /**< 两个 PI 域的寄存器。 */
} pi_regs_t;

#define PI_BASE                     (0x04600000UL)
#define PI                          ((pi_regs_t *) PI_BASE)

#define PI_SR_DMA_BUSY              (1 << 0)
#define PI_SR_IO_BUSY               (1 << 1)
#define PI_SR_DMA_ERROR             (1 << 2)
#define PI_SR_RESET                 (1 << 0)
#define PI_SR_CLR_INTR              (1 << 1)

#define ROM_DDIPL_BASE              (0x06000000UL)
#define ROM_DDIPL                   ((io32_t *) ROM_DDIPL_BASE)

#define ROM_CART_BASE               (0x10000000UL)
#define ROM_CART                    ((io32_t *) ROM_CART_BASE)

/**
 * @brief 从 CPU IO 地址读取数值。
 * 
 * @param address 要读取的地址。
 * @return 从该地址读出的数值。
 */
static inline uint32_t cpu_io_read (io32_t *address) {
    io32_t *uncached = UNCACHED(address);
    uint32_t value = *uncached;
    return value;
}

/**
 * @brief 向 CPU IO 地址写入数值。
 * 
 * @param address 要写入的地址。
 * @param value 要写入的数值。
 */
static inline void cpu_io_write (io32_t *address, uint32_t value) {
    io32_t *uncached = UNCACHED(address);
    *uncached = value;
}

#endif /* BOOT_IO_H__ */
