/**
 * @file sc64_ll.c
 * @brief SummerCart64 底层函数
 * @ingroup flashcart
 */

#include <libdragon.h>

#include "../flashcart_utils.h"
#include "sc64_ll.h"

/** @brief SummerCart64 寄存器结构体。 */
typedef struct {
    uint32_t SR_CMD; /**< 命令状态寄存器。 */
    uint32_t DATA[2]; /**< 数据寄存器。 */
    uint32_t IDENTIFIER; /**< 标识符寄存器。 */
    uint32_t KEY; /**< 密钥寄存器。 */
} sc64_regs_t;

#define SC64_REGS_BASE          (0x1FFF0000UL)
#define SC64_REGS               ((sc64_regs_t *) SC64_REGS_BASE)

#define SC64_SR_CMD_ERROR       (1 << 30)
#define SC64_SR_CPU_BUSY        (1 << 31)

/** @brief 命令报告超时之前忙轮询次数的上限。 */
#define SC64_BUSY_POLL_LIMIT    (0x1000000UL)

#define SC64_KEY_LOCK           (0xFFFFFFFFUL)

/** @brief SummerCart64 命令 ID。 */
typedef enum {
    CMD_ID_VERSION_GET          = 'V',
    CMD_ID_CONFIG_GET           = 'c',
    CMD_ID_CONFIG_SET           = 'C',
    CMD_ID_DISK_MAPPING_SET     = 'D',
    CMD_ID_WRITEBACK_PENDING    = 'w',
    CMD_ID_WRITEBACK_SD_INFO    = 'W',
    CMD_ID_FLASH_WAIT_BUSY      = 'p',
    CMD_ID_FLASH_ERASE_BLOCK    = 'P',
    CMD_ID_DIAGNOSTIC_GET       = '%',
} sc64_cmd_id_t;

/** @brief SummerCart64 命令结构体。 */
typedef struct {
    sc64_cmd_id_t id; /**< 命令 ID。 */
    uint32_t arg[2]; /**< 命令参数。 */
    uint32_t rsp[2]; /**< 命令响应。 */
} sc64_cmd_t;

/**
 * @brief 在 SummerCart64 上执行命令。
 * 
 * @param cmd 命令结构体指针。
 * @return sc64_error_t 错误码。
 */
static sc64_error_t sc64_ll_execute_cmd (sc64_cmd_t *cmd) {
    io_write((uint32_t) (&SC64_REGS->DATA[0]), cmd->arg[0]);
    io_write((uint32_t) (&SC64_REGS->DATA[1]), cmd->arg[1]);

    io_write((uint32_t) (&SC64_REGS->SR_CMD), (cmd->id & 0xFF));

    uint32_t sr;
    uint32_t busy_polls = 0;
    do {
        sr = io_read((uint32_t) (&SC64_REGS->SR_CMD));
        if (++busy_polls > SC64_BUSY_POLL_LIMIT) {
            return SC64_ERROR_TIMEOUT;
        }
    } while (sr & SC64_SR_CPU_BUSY);

    if (sr & SC64_SR_CMD_ERROR) {
        return (sc64_error_t) (io_read((uint32_t) (&SC64_REGS->DATA[0])));
    }

    cmd->rsp[0] = io_read((uint32_t) (&SC64_REGS->DATA[0]));
    cmd->rsp[1] = io_read((uint32_t) (&SC64_REGS->DATA[1]));

    return SC64_OK;
}

/**
 * @brief 锁定 SummerCart64。
 */
void sc64_ll_lock (void) {
    io_write((uint32_t) (&SC64_REGS->KEY), SC64_KEY_LOCK);
}

/**
 * @brief 获取 SummerCart64 的固件版本。
 * 
 * @param major 用于存储主版本号的指针。
 * @param minor 用于存储次版本号的指针。
 * @param revision 用于存储修订号的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_version (uint16_t *major, uint16_t *minor, uint32_t *revision) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_VERSION_GET
    };
    sc64_error_t error = sc64_ll_execute_cmd(&cmd);
    *major = ((cmd.rsp[0] >> 16) & 0xFFFF);
    *minor = (cmd.rsp[0] & 0xFFFF);
    *revision = cmd.rsp[1];
    return error;
}

/**
 * @brief 从 SummerCart64 获取配置值。
 * 
 * @param id 配置 ID。
 * @param value 用于存储配置值的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_config (sc64_cfg_id_t id, uint32_t *value) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_CONFIG_GET,
        .arg = { id }
    };
    sc64_error_t error = sc64_ll_execute_cmd(&cmd);
    *value = cmd.rsp[1];
    return error;
}

/**
 * @brief 在 SummerCart64 上设置配置值。
 * 
 * @param id 配置 ID。
 * @param value 配置值。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_set_config (sc64_cfg_id_t id, uint32_t value) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_CONFIG_SET,
        .arg = { id, value }
    };
    return sc64_ll_execute_cmd(&cmd);
}

/**
 * @brief 在 SummerCart64 上设置磁盘映射。
 * 
 * @param disk_mapping 磁盘映射结构体指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_set_disk_mapping (sc64_disk_mapping_t *disk_mapping) {
    int disk_count = disk_mapping->count;

    if (disk_count <= 0 || disk_count > 4) {
        return SC64_ERROR_BAD_ARGUMENT;
    }

    uint32_t info[8] __attribute__((aligned(8)));

    for (int i = 0; i < disk_count; i++) {
        info[i * 2] = disk_mapping->disks[i].thb_table;
        info[(i * 2) + 1] = disk_mapping->disks[i].sector_table;
    }

    uint32_t length = (disk_mapping->count * 2 * sizeof(uint32_t));

    pi_dma_write_data(info, SC64_BUFFERS->BUFFER, length);

    sc64_cmd_t cmd = {
        .id = CMD_ID_DISK_MAPPING_SET,
        .arg = { (uint32_t) (SC64_BUFFERS->BUFFER), length }
    };

    return sc64_ll_execute_cmd(&cmd);
}

/**
 * @brief 检查 SummerCart64 上是否有待处理的写回。
 * 
 * @param pending 用于存储待处理状态的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_writeback_pending (bool *pending) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_WRITEBACK_PENDING
    };
    sc64_error_t error = sc64_ll_execute_cmd(&cmd);
    *pending = (cmd.rsp[0] != 0);
    return error;
}

/**
 * @brief 在 SummerCart64 上启用写回。
 * 
 * @param address 要启用写回的地址。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_writeback_enable (void *address) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_WRITEBACK_SD_INFO,
        .arg = { (uint32_t) (address) }
    };
    return sc64_ll_execute_cmd(&cmd);
}

/**
 * @brief 等待 SummerCart64 上的闪存进入空闲状态。
 * 
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_wait_busy (void) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_FLASH_WAIT_BUSY,
        .arg = { true }
    };
    return sc64_ll_execute_cmd(&cmd);
}

/**
 * @brief 获取 SummerCart64 上的闪存擦除块大小。
 * 
 * @param erase_block_size 用于存储擦除块大小的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_get_erase_block_size (size_t *erase_block_size) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_FLASH_WAIT_BUSY,
        .arg = { false }
    };
    sc64_error_t error = sc64_ll_execute_cmd(&cmd);
    *erase_block_size = (size_t) (cmd.rsp[0]);
    return error;
}

/**
 * @brief 擦除 SummerCart64 上的一个闪存块。
 * 
 * @param address 要擦除的块的地址。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_flash_erase_block (void *address) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_FLASH_ERASE_BLOCK,
        .arg = { (uint32_t) (address) }
    };
    return sc64_ll_execute_cmd(&cmd);
}

/**
 * @brief 从 SummerCart64 获取诊断值。
 *
 * @param id 诊断 ID。
 * @param value 用于存储诊断值的指针。
 * @return sc64_error_t 错误码。
 */
sc64_error_t sc64_ll_get_diagnostic (sc64_diagnostic_id_t id, uint32_t *value) {
    sc64_cmd_t cmd = {
        .id = CMD_ID_DIAGNOSTIC_GET,
        .arg = { id }
    };

    sc64_error_t error = sc64_ll_execute_cmd(&cmd);
    if (error != SC64_OK) {
        return error;
    }

    *value = cmd.rsp[1];
    return SC64_OK;
}
