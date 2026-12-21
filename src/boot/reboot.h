/**
 * @file reboot.h
 * @brief 重启相关定义。
 * @ingroup boot
 */

#ifndef REBOOT_H__
#define REBOOT_H__

#ifndef __ASSEMBLER__

#include <stdint.h>
#include <stddef.h>

/**
 * @brief 重启代码的起始地址。
 *
 * 此变量标记重启代码段的起始地址。
 */
extern uint32_t reboot_start __attribute__((section(".text")));

/**
 * @brief 重启代码的大小。
 *
 * 此变量保存重启代码段的大小。
 */
extern size_t reboot_size __attribute__((section(".text")));

#endif // __ASSEMBLER__

#endif // REBOOT_H__
