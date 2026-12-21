#!/bin/bash
# 构建即时存档 hook、借用模式监视器和向量页片段，并重新生成 src/boot/hook_blob.c / hook_blob.h。需要与菜单相同的 libdragon
# 工具链（N64_INST 或 /opt/libdragon）。本目录中的输入文件包括：entry.S、state.S、hook.c、ss_overlay.c、ss_font.h、ff_core.c、
# ff_core.h、ff_ucode.h、ff_view.c、hook.ld（hook）；lowpage.S、lowpage.ld、lowpage_alt.ld（向量页片段）；monitor.S、monitor.ld、
# pakcrc.inc（卡带监视器）。每次运行先为 64 MiB 游戏构建 blob（相同源码并设置 SC64SS_CARD_DIRECT=1，生成 hook64.bin 及其监视器），
# 再为其他游戏构建，并将两者写入生成文件。这些文件纳入版本控制，因此仅在源码变更后运行即可。
set -euo pipefail
cd "$(dirname "$0")"

export PATH="$PATH:${N64_INST:-/opt/libdragon}/bin"
CC=mips64-elf-gcc
OBJCOPY=mips64-elf-objcopy

# hook 在游戏异常处理程序中运行，没有独立运行时环境：使用 freestanding 模式和软浮点（不能改动游戏的 FPU 状态），不生成跳转表
#（不使用 GOT），零初始化数据保存在 .data 中（运行时没有代码清零 .bss）。
CFLAGS="-march=vr4300 -mtune=vr4300 -mfix4300 -mabi=o64 -msoft-float \
 -mno-abicalls -fno-pic -G0 -ffreestanding -nostdlib -fno-builtin -ffunction-sections -fdata-sections \
 -fno-jump-tables -fno-zero-initialized-in-bss -Os -Wall -Wextra -Werror \
 -DSC64SS_CARD_DIRECT=${SC64SS_CARD_DIRECT:-0}"

BASE=0x807D0000
CD="${SC64SS_CARD_DIRECT:-0}"
if [ "$CD" != "1" ]; then
    SC64SS_CARD_DIRECT=1 bash "$0"   # 先构建 64 MiB 游戏的 blob（hook64.bin、hook64.cfgoff）；普通布局随后会将其嵌入
fi
OUT=hook.bin
if [ "$CD" = "1" ]; then OUT=hook64.bin; fi
$CC $CFLAGS -c entry.S -o entry.o
$CC $CFLAGS -c state.S -o state.o
$CC $CFLAGS -c hook.c -o hook.o
$CC $CFLAGS -nostartfiles -Wl,-T,hook.ld -Wl,--gc-sections -Wl,--defsym,HOOK_BASE=$BASE -Wl,-Map=hook.map -o hook.elf entry.o state.o hook.o

# blob 必须自包含：若 .bss 非空，其中的状态将未经初始化，因为运行时不会清零。
BSS_SIZE=$(mips64-elf-size -A hook.elf | awk '$1==".bss"{print $2}')
if [ -n "${BSS_SIZE:-}" ] && [ "$BSS_SIZE" != "0" ]; then
    echo "ERROR: .bss is $BSS_SIZE bytes (must be 0 - give every static an initialiser)" >&2
    exit 1
fi

$OBJCOPY -O binary hook.elf $OUT
SIZE=$(stat -c%s $OUT)
# 128 KiB：RDRAM 中 hook 所在区域（0x807D0000..0x807F0000）及卡带暂存区大小。
if [ "$SIZE" -gt 131072 ]; then
    echo "ERROR: $OUT is $SIZE bytes (must fit 128 KiB)" >&2
    exit 1
fi
echo "$OUT: $SIZE bytes (base $BASE, entry _start)"
# 启动配置块（槽位表、触发键）；菜单会修补暂存 blob 中的此结构
CFG_ADDR=$(mips64-elf-nm hook.elf | awk '$3=="hook_cfg"{print $1}')
CFG_OFF=$(( 0x$CFG_ADDR - $BASE ))
echo "hook_cfg at offset $CFG_OFF"
if [ "$CD" = "1" ]; then echo "$CFG_OFF" > hook64.cfgoff; exit 0; fi   # 卡带直连 blob：普通布局构建会将其嵌入

# ---- 借用 RAM 模式：向量页片段（lowpage.S）和卡带监视器（monitor.S）。布局常量取自 hook.c；监视器链接到 MONITOR_PI 的 kseg1
# 别名，并通过地址访问 RAM 例程和暂存配置。
hc() { python3 -c "import re,sys;print(int(re.search(r'#define\s+%s\s+(0x[0-9A-Fa-f]+)u' % sys.argv[1], open('hook.c').read()).group(1), 0))" "$1"; }
MON_PI=$(hc MONITOR_PI); STASH_PI=$(hc STASH_PI); STAGING_PI=$(hc HOOK_STAGING_PI); CTX_PI=$(hc CTX_PI)
VPAK_PI=$(hc VPAK_PI); VPAK_CTL_PI=$(hc VPAK_CTL_PI)
CTX_KSEG1=$(( 0xA0000000 + CTX_PI ))
VPAK_KSEG1=$(( 0xA0000000 + VPAK_PI ))    # 监视器服务程序原位读取的记忆卡镜像
VPAK_CRC=$(( 0xA0000000 + $(hc VPAK_CRC_PI) ))   # 镜像分块 CRC 表（菜单启动时计算）
PAK_CTL=$(( 0xA0000000 + VPAK_CTL_PI ))   # 控制块（状态、脏标记时间和修补位置指令）
MON_BASE=$(( 0xA0000000 + MON_PI ))
MON_TICK=$(( MON_BASE + 0x100 ))
MON_INSTALL=$(( MON_BASE + 0x3000 ))   # 门控安装器（monitor.S、monitor.ld）通过 lui/ori 跳转，因此必须与 MON_BASE 共用高位
[ "$(( MON_INSTALL >> 16 ))" -eq "$(( MON_BASE >> 16 ))" ] || { echo "ERROR: the installer's address crosses a 64 KiB boundary" >&2; exit 1; }
CFG_ADDR=$(( 0xA0000000 + STAGING_PI + CFG_OFF ))
HOOK_LEN1=$(( ((SIZE + 15) & ~15) - 1 ))
$CC $CFLAGS -c lowpage.S -o lowpage.o
$CC $CFLAGS -nostartfiles -Wl,-T,lowpage.ld -Wl,--defsym,MON_TICK=$MON_TICK -Wl,--defsym,MON_INSTALL=$MON_INSTALL -Wl,--defsym,GAME_TAIL=0x80000120 -o lowpage.elf lowpage.o
for f in f0f0 f110 f130 f1dc f360 fexit; do $OBJCOPY -O binary -j .$f lowpage.elf lp_$f.bin; done
fsz() { stat -c%s "$1"; }
[ "$(fsz lp_f0f0.bin)" -le 16 ]  || { echo "ERROR: lowpage 0x0F0 fragment is $(fsz lp_f0f0.bin) bytes (max 16)" >&2; exit 1; }
[ "$(fsz lp_f110.bin)" -le 16 ]  || { echo "ERROR: lowpage 0x110 fragment is $(fsz lp_f110.bin) bytes (max 16)" >&2; exit 1; }
[ "$(fsz lp_f130.bin)" -le 80 ]  || { echo "ERROR: lowpage 0x130 fragment is $(fsz lp_f130.bin) bytes (max 80)" >&2; exit 1; }
[ "$(fsz lp_f1dc.bin)" -le 36 ]  || { echo "ERROR: lowpage 0x1DC fragment is $(fsz lp_f1dc.bin) bytes (max 36)" >&2; exit 1; }
[ "$(fsz lp_f360.bin)" -le 144 ] || { echo "ERROR: lowpage 0x360 fragment is $(fsz lp_f360.bin) bytes (max 144)" >&2; exit 1; }
[ "$(fsz lp_fexit.bin)" -le 36 ] || { echo "ERROR: lowpage EXIT fragment is $(fsz lp_fexit.bin) bytes (max 36)" >&2; exit 1; }
lpsym() { mips64-elf-nm lowpage.elf | awk -v s="$1" '$3==s{print "0x"$1}'; }
LP_DMA=$(lpsym lp_dma); LP_PIO_W=$(lpsym lp_pio_w)
LP_EXIT=0x800001DC; LP_EXIT_ERET=$(lpsym lp_exit_eret)   # 安装后 EXIT 所在位置（mon_install 会用 lp_fexit.bin 覆盖安装前的检查代码）
$CC $CFLAGS -Wa,--defsym,SCRATCH=0x10 -c monitor.S -o monitor.o   # 寄存器暂存区的位置（参见 monitor.S）
$CC $CFLAGS -nostartfiles -Wl,-T,monitor.ld -Wl,--defsym,MON_BASE=$MON_BASE -Wl,--defsym,CFG_ADDR=$CFG_ADDR \
    -Wl,--defsym,HOOK_LEN1=$HOOK_LEN1 -Wl,--defsym,STAGING_PI=$STAGING_PI -Wl,--defsym,STASH_PI=$STASH_PI \
    -Wl,--defsym,LP_DMA=$LP_DMA -Wl,--defsym,LP_PIO_W=$LP_PIO_W \
    -Wl,--defsym,LP_EXIT=$LP_EXIT -Wl,--defsym,LP_EXIT_ERET=$LP_EXIT_ERET \
    -Wl,--defsym,CTX_KSEG1=$CTX_KSEG1 -Wl,--defsym,VPAK_KSEG1=$VPAK_KSEG1 -Wl,--defsym,PAK_CTL=$PAK_CTL \
    -Wl,--defsym,VPAK_CRC=$VPAK_CRC -o monitor.elf monitor.o
MON_TICK_AT=$(mips64-elf-nm monitor.elf | awk '$3=="mon_tick"{print "0x"$1}')
[ "$(( MON_TICK_AT ))" -eq "$MON_TICK" ] || { echo "ERROR: mon_tick at $MON_TICK_AT, expected $(printf 0x%x $MON_TICK)" >&2; exit 1; }
MON_PAK_AT=$(mips64-elf-nm monitor.elf | awk '$3=="mon_pak_hit"{print "0x"$1}')
[ "$(( MON_PAK_AT ))" -eq "$(( MON_BASE + 0x1200 ))" ] || { echo "ERROR: mon_pak_hit at $MON_PAK_AT, expected $(printf 0x%x $(( MON_BASE + 0x1200 )))" >&2; exit 1; }
# 各段不能互相覆盖（ld 不会检查固定地址布局是否重叠）
secend() { mips64-elf-objdump -h monitor.elf | awk -v s="$1" '$2==s{print "0x"$4"+0x"$3}'; }
[ "$(( $(secend .text) ))" -le "$(( MON_BASE + 0x1200 ))" ] || { echo "ERROR: the monitor's .text runs past +0x1200 (the pak server)" >&2; exit 1; }
[ "$(( $(secend .pak) ))" -le "$(( MON_BASE + 0x2200 ))" ] || { echo "ERROR: the pak server runs past +0x2200 (the load epilogue)" >&2; exit 1; }
[ "$(( $(secend .epil) ))" -le "$(( MON_BASE + 0x3000 ))" ] || { echo "ERROR: the load epilogue runs past +0x3000 (the installer)" >&2; exit 1; }
MON_EPIL_AT=$(mips64-elf-nm monitor.elf | awk '$3=="mon_epi_load"{print "0x"$1}')
[ "$(( MON_EPIL_AT ))" -eq "$(( MON_BASE + 0x2200 ))" ] || { echo "ERROR: mon_epi_load at $MON_EPIL_AT, expected $(printf 0x%x $(( MON_BASE + 0x2200 )))" >&2; exit 1; }
MON_INST_AT=$(mips64-elf-nm monitor.elf | awk '$3=="mon_install"{print "0x"$1}')
[ "$(( MON_INST_AT ))" -eq "$MON_INSTALL" ] || { echo "ERROR: mon_install at $MON_INST_AT, expected $(printf 0x%x $MON_INSTALL)" >&2; exit 1; }
$OBJCOPY -O binary monitor.elf monitor.bin
[ "$(fsz monitor.bin)" -le 16384 ] || { echo "ERROR: monitor.bin is $(fsz monitor.bin) bytes (max 16384)" >&2; exit 1; }
echo "borrowed mode: monitor $(fsz monitor.bin) bytes at $(printf 0x%08x $MON_PI); lowpage fragments 0F0/110/130/1DC/360/EXIT = $(fsz lp_f0f0.bin)/$(fsz lp_f110.bin)/$(fsz lp_f130.bin)/$(fsz lp_f1dc.bin)/$(fsz lp_f360.bin)/$(fsz lp_fexit.bin) bytes"

# 同一监视器的另一个版本将寄存器暂存区放在 0x2A8（monitor.S SCRATCH），供自身代码位于 0x000..0x07F 的游戏使用
#（《GoldenEye》的 TLB 重填处理程序位于此处）；菜单根据游戏标题选择版本（load_rom.c）。代码相同，仅立即数不同，因此大小必须一致。
$CC $CFLAGS -Wa,--defsym,SCRATCH=0x2A8 -c monitor.S -o monitor_hi.o
$CC $CFLAGS -nostartfiles -Wl,-T,monitor.ld -Wl,--defsym,MON_BASE=$MON_BASE -Wl,--defsym,CFG_ADDR=$CFG_ADDR -Wl,--defsym,HOOK_LEN1=$HOOK_LEN1 -Wl,--defsym,STAGING_PI=$STAGING_PI -Wl,--defsym,STASH_PI=$STASH_PI -Wl,--defsym,LP_DMA=$LP_DMA -Wl,--defsym,LP_PIO_W=$LP_PIO_W -Wl,--defsym,LP_EXIT=$LP_EXIT -Wl,--defsym,LP_EXIT_ERET=$LP_EXIT_ERET -Wl,--defsym,CTX_KSEG1=$CTX_KSEG1 -Wl,--defsym,VPAK_KSEG1=$VPAK_KSEG1 -Wl,--defsym,PAK_CTL=$PAK_CTL -Wl,--defsym,VPAK_CRC=$VPAK_CRC -o monitor_hi.elf monitor_hi.o
$OBJCOPY -O binary monitor_hi.elf monitor_hi.bin
[ "$(fsz monitor_hi.bin)" -eq "$(fsz monitor.bin)" ] || { echo "ERROR: monitor_hi.bin ($(fsz monitor_hi.bin) bytes) differs in size from monitor.bin" >&2; exit 1; }

# ---- 卡带直连模式下的借用布局：同一监视器和向量页片段链接到闪存表所在块，暂存区位于存储卡（monitor.S CARD_STASH），
# 上下文和配置镜像位于数据缓冲区（hook.c CD_*）。存在 hook64.bin 时构建。
if [ -f hook64.bin ]; then
    MON64_PI=$(hc CD_MONITOR_PI)
    MON64_BASE=$(( 0xA0000000 + MON64_PI ))
    MON64_TICK=$(( MON64_BASE + 0x100 ))
    MON64_INSTALL=$(( MON64_BASE + 0x3000 ))
    [ "$(( MON64_INSTALL >> 16 ))" -eq "$(( MON64_BASE >> 16 ))" ] || { echo "ERROR: the card-direct installer's address crosses a 64 KiB boundary" >&2; exit 1; }
    CFG64_ADDR=$(hc CD_CFG_MIRROR)
    CTX64=$(hc CD_CTX_KSEG1)
    STAGING64=$(hc CD_STAGING_PI)
    STASH64_SEC=$(( 0xA0000000 + $(hc CD_STASH_INFO_PI) + 4 ))
    HOOK64_LEN1=$(( (($(stat -c%s hook64.bin) + 15) & ~15) - 1 ))
    $CC $CFLAGS -nostartfiles -Wl,-T,lowpage.ld -Wl,--defsym,MON_TICK=$MON64_TICK -Wl,--defsym,MON_INSTALL=$MON64_INSTALL -Wl,--defsym,GAME_TAIL=0x80000120 -o lowpage64.elf lowpage.o
    for f in f0f0 f110 f130 f1dc f360 fexit; do $OBJCOPY -O binary -j .$f lowpage64.elf lp64_$f.bin; done
    $CC $CFLAGS -Wa,--defsym,SCRATCH=0x10 -Wa,--defsym,CARD_STASH=1 -c monitor.S -o monitor64.o
    $CC $CFLAGS -nostartfiles -Wl,-T,monitor.ld -Wl,--defsym,MON_BASE=$MON64_BASE -Wl,--defsym,CFG_ADDR=$CFG64_ADDR \
        -Wl,--defsym,HOOK_LEN1=$HOOK64_LEN1 -Wl,--defsym,STAGING_PI=$STAGING64 -Wl,--defsym,STASH_PI=$STASH_PI \
        -Wl,--defsym,LP_DMA=$LP_DMA -Wl,--defsym,LP_PIO_W=$LP_PIO_W \
        -Wl,--defsym,LP_EXIT=$LP_EXIT -Wl,--defsym,LP_EXIT_ERET=$LP_EXIT_ERET \
        -Wl,--defsym,CTX_KSEG1=$CTX64 -Wl,--defsym,VPAK_KSEG1=$VPAK_KSEG1 -Wl,--defsym,PAK_CTL=$PAK_CTL \
        -Wl,--defsym,VPAK_CRC=$VPAK_CRC -Wl,--defsym,STASH_SEC=$STASH64_SEC -o monitor64.elf monitor64.o
    MON64_TICK_AT=$(mips64-elf-nm monitor64.elf | awk '$3=="mon_tick"{print "0x"$1}')
    [ "$(( MON64_TICK_AT ))" -eq "$MON64_TICK" ] || { echo "ERROR: card-direct mon_tick at $MON64_TICK_AT" >&2; exit 1; }
    [ "$(( $(mips64-elf-objdump -h monitor64.elf | awk '$2==".text"{print "0x"$4"+0x"$3}') ))" -le "$(( MON64_BASE + 0x1200 ))" ] || { echo "ERROR: the card-direct monitor's .text runs past +0x1200" >&2; exit 1; }
    MON64_EPIL_AT=$(mips64-elf-nm monitor64.elf | awk '$3=="mon_epi_load"{print "0x"$1}')
    [ "$(( MON64_EPIL_AT ))" -eq "$(( MON64_BASE + 0x2200 ))" ] || { echo "ERROR: card-direct mon_epi_load at $MON64_EPIL_AT" >&2; exit 1; }
    MON64_INST_AT=$(mips64-elf-nm monitor64.elf | awk '$3=="mon_install"{print "0x"$1}')
    [ "$(( MON64_INST_AT ))" -eq "$MON64_INSTALL" ] || { echo "ERROR: card-direct mon_install at $MON64_INST_AT" >&2; exit 1; }
    $OBJCOPY -O binary monitor64.elf monitor64.bin
    [ "$(fsz monitor64.bin)" -le 16384 ] || { echo "ERROR: monitor64.bin is $(fsz monitor64.bin) bytes (max 16384)" >&2; exit 1; }
    echo "card-direct borrowed placement: monitor $(fsz monitor64.bin) bytes at $(printf 0x%08x $MON64_PI), hook64 $(stat -c%s hook64.bin) bytes"
    # 备用向量页布局（lowpage.S SC64SS_LP_ALT、lowpage_alt.ld；monitor.S LP_ALT）：引擎位于 0x360，门控位于 0x200，
    # 前置代码位于 0x3C0；若游戏清除此页，卡带安装器会恢复这些片段（《Pokemon Stadium 2》）。使用带备用安装器的同一监视器，
    # 菜单按游戏标题选择此布局。
    $CC $CFLAGS -DSC64SS_LP_ALT=1 -c lowpage.S -o lowpage_alt.o
    $CC $CFLAGS -nostartfiles -Wl,-T,lowpage_alt.ld -Wl,--defsym,MON_TICK=$MON64_TICK -Wl,--defsym,MON_INSTALL=$MON64_INSTALL -Wl,--defsym,GAME_TAIL=0x80000120 -o lowpage64b.elf lowpage_alt.o
    for f in f0f0 f110 f130 fexit f360 f3c0; do $OBJCOPY -O binary -j .$f lowpage64b.elf lp64b_$f.bin; done
    [ "$(fsz lp64b_f360.bin)" -le 144 ] || { echo "ERROR: the alt gate fragment is $(fsz lp64b_f360.bin) bytes (max 144)" >&2; exit 1; }
    [ "$(fsz lp64b_f3c0.bin)" -le 48 ] || { echo "ERROR: the alt front fragment is $(fsz lp64b_f3c0.bin) bytes (max 48)" >&2; exit 1; }
    [ "$(fsz lp64b_fexit.bin)" -le 36 ] || { echo "ERROR: the alt EXIT fragment is $(fsz lp64b_fexit.bin) bytes (max 36)" >&2; exit 1; }
    lpsym64b() { mips64-elf-nm lowpage64b.elf | awk -v s="$1" '$3==s{print "0x"$1}'; }
    LP64B_DMA=$(lpsym64b lp_dma); LP64B_PIO_W=$(lpsym64b lp_pio_w); LP64B_EXIT_ERET=$(lpsym64b lp_exit_eret)
    [ "$(( LP64B_PIO_W ))" -eq "$(( LP_PIO_W ))" ] || { echo "ERROR: the alt helper moved" >&2; exit 1; }
    $CC $CFLAGS -Wa,--defsym,SCRATCH=0x10 -Wa,--defsym,CARD_STASH=1 -Wa,--defsym,LP_ALT=1 -c monitor.S -o monitor64b.o
    $CC $CFLAGS -nostartfiles -Wl,-T,monitor.ld -Wl,--defsym,MON_BASE=$MON64_BASE -Wl,--defsym,CFG_ADDR=$CFG64_ADDR \
        -Wl,--defsym,HOOK_LEN1=$HOOK64_LEN1 -Wl,--defsym,STAGING_PI=$STAGING64 -Wl,--defsym,STASH_PI=$STASH_PI \
        -Wl,--defsym,LP_DMA=$LP64B_DMA -Wl,--defsym,LP_PIO_W=$LP64B_PIO_W \
        -Wl,--defsym,LP_EXIT=$LP_EXIT -Wl,--defsym,LP_EXIT_ERET=$LP64B_EXIT_ERET \
        -Wl,--defsym,CTX_KSEG1=$CTX64 -Wl,--defsym,VPAK_KSEG1=$VPAK_KSEG1 -Wl,--defsym,PAK_CTL=$PAK_CTL \
        -Wl,--defsym,VPAK_CRC=$VPAK_CRC -Wl,--defsym,STASH_SEC=$STASH64_SEC -o monitor64b.elf monitor64b.o
    for sym in mon_tick:0x100 mon_epi_load:0x2200 mon_install:0x3000; do
        at=$(mips64-elf-nm monitor64b.elf | awk -v s="${sym%%:*}" '$3==s{print "0x"$1}')
        [ "$(( at ))" -eq "$(( MON64_BASE + ${sym##*:} ))" ] || { echo "ERROR: alt monitor ${sym%%:*} at $at" >&2; exit 1; }
    done
    [ "$(( $(mips64-elf-objdump -h monitor64b.elf | awk '$2==".text"{print "0x"$4"+0x"$3}') ))" -le "$(( MON64_BASE + 0x1200 ))" ] || { echo "ERROR: the alt monitor's .text runs past +0x1200" >&2; exit 1; }
    $OBJCOPY -O binary monitor64b.elf monitor64b.bin
    [ "$(fsz monitor64b.bin)" -le 16384 ] || { echo "ERROR: monitor64b.bin is $(fsz monitor64b.bin) bytes (max 16384)" >&2; exit 1; }
    echo "alt vector-page layout: monitor $(fsz monitor64b.bin) bytes; gate/front/EXIT = $(fsz lp64b_f360.bin)/$(fsz lp64b_f3c0.bin)/$(fsz lp64b_fexit.bin) bytes"
fi

python3 - "$SIZE" "$CFG_OFF" <<'EOF'
import re, struct, sys
size = int(sys.argv[1])
cfg_off = int(sys.argv[2])
words = []
with open("hook.bin", "rb") as f:
    data = f.read()
data += b"\x00" * ((4 - len(data) % 4) % 4)
for i in range(0, len(data), 4):
    words.append(struct.unpack(">I", data[i:i+4])[0])

def words_of(path):
    d = open(path, "rb").read()
    d += b"\x00" * ((4 - len(d) % 4) % 4)
    return [struct.unpack(">I", d[i:i+4])[0] for i in range(0, len(d), 4)]
# 借用 RAM 模式：向量页片段（由启动修补器复制到位）和监视器（由菜单写入卡带）
frags = [("sc64ss_lowpage_0f0", 0x800000F0, words_of("lp_f0f0.bin")),
         ("sc64ss_lowpage_110", 0x80000110, words_of("lp_f110.bin")),
         ("sc64ss_lowpage_130", 0x80000130, words_of("lp_f130.bin")),
         ("sc64ss_lowpage_1dc", 0x800001DC, words_of("lp_f1dc.bin")),
         ("sc64ss_lowpage_360", 0x80000360, words_of("lp_f360.bin"))]
monitor = words_of("monitor.bin")
monitor_hi = words_of("monitor_hi.bin")   # 位于 0x2A8 的暂存区版本（参见 build.sh）
# 64 MiB ROM 使用的卡带直连 blob（刚才由相同源码并设置 SC64SS_CARD_DIRECT=1 构建）
import os
hook64 = words_of("hook64.bin") if os.path.exists("hook64.bin") else []
hook64_size = os.path.getsize("hook64.bin") if hook64 else 0
hook64_cfg = int(open("hook64.cfgoff").read().strip()) if hook64 else 0
monitor64 = words_of("monitor64.bin") if (hook64 and os.path.exists("monitor64.bin")) else []
frags64 = [("sc64ss_lowpage64_0f0", 0x800000F0, words_of("lp64_f0f0.bin")),
           ("sc64ss_lowpage64_110", 0x80000110, words_of("lp64_f110.bin")),
           ("sc64ss_lowpage64_130", 0x80000130, words_of("lp64_f130.bin")),
           ("sc64ss_lowpage64_1dc", 0x800001DC, words_of("lp64_f1dc.bin")),
           ("sc64ss_lowpage64_360", 0x80000360, words_of("lp64_f360.bin"))] if monitor64 else []
# 备用向量页布局（LP_ALT）：使用备用安装器版本的同一监视器，以及为其链接的片段（门控位于 0x200、前置代码位于 0x3C0、
# EXIT 从起始处偏移 0x1DC）
monitor64b = words_of("monitor64b.bin") if (monitor64 and os.path.exists("monitor64b.bin")) else []
frags64b = [("sc64ss_lowpage64b_0f0", 0x800000F0, words_of("lp64b_f0f0.bin")),
            ("sc64ss_lowpage64b_110", 0x80000110, words_of("lp64b_f110.bin")),
            ("sc64ss_lowpage64b_130", 0x80000130, words_of("lp64b_f130.bin")),
            ("sc64ss_lowpage64b_1dc", 0x800001DC, words_of("lp64b_fexit.bin")),
            ("sc64ss_lowpage64b_200", 0x80000200, words_of("lp64b_f360.bin")),
            ("sc64ss_lowpage64b_3c0", 0x800003C0, words_of("lp64b_f3c0.bin"))] if monitor64b else []
FRAGS64B_NAMES = ("sc64ss_lowpage64b_0f0", "sc64ss_lowpage64b_110", "sc64ss_lowpage64b_130", "sc64ss_lowpage64b_1dc", "sc64ss_lowpage64b_200", "sc64ss_lowpage64b_3c0")

# 从 hook 源码读取卡带布局和槽位几何参数，确保只有一个权威来源
src = open("hook.c").read() + open("ss_overlay.c").read()
def const(name):
    m = re.search(r"^#define\s+%s\s+(0x[0-9A-Fa-f]+|\d+)u?\b" % name, src, re.M)
    if not m:
        sys.exit("layout constant %s not found in the hook sources" % name)
    return int(m.group(1), 0)
layout = [("SC64SS_HOOK_STAGING_PI", const("HOOK_STAGING_PI"), "hook 暂存副本的卡带 PI 地址（128 KiB）"),
          ("SC64SS_FRAME_STASH_PI", const("FRAME_STASH_PI"), "画面暂存区的卡带 PI 地址"),
          ("SC64SS_FRAME_STASH_LEN", const("FRAME_STASH_LEN"), "画面暂存区大小"),
          ("SC64SS_STATE_SLOT_LEN", const("STATE_SLOT_LEN"), "卡带 SDRAM 中单个存档槽的步长"),
          ("SC64SS_STATE_HDR_OFF", const("STATE_HDR_OFF"), "槽位/SD 文件中的存档头部偏移"),
          ("SC64SS_STATE_THUMB_OFF", const("STATE_THUMB_OFF"), "槽位/SD 文件中的缩略图偏移"),
          ("SC64SS_SD_TABLE_OFF", const("SD_TABLE_OFF"), "槽位中 SD 文件扇区表的偏移（由菜单写入）"),
          ("SC64SS_SD_FILE_SECTORS", const("SD_FILE_SECTORS"), "普通模式存档文件的扇区数（头部 + 镜像）"),
          ("SC64SS_STATE_IMAGE_OFF", const("STATE_IMAGE_OFF"), "槽位/SD 文件中 RAM 镜像的偏移"),
          ("SC64SS_SD_RUNS_MAX", const("SD_RUNS_MAX"), "运行表容量"),
          ("SC64SS_SD_RUNS_MAGIC", const("SD_RUNS_MAGIC"), "运行表标记“SDR1”"),
          ("SC64SS_SLOTS_MAX", const("CFG_SLOTS_MAX"), "槽位表容量"),
          ("SC64SS_VPAK_PI", const("VPAK_PI"), "虚拟 Controller Pak 镜像的卡带 PI 地址（运行表紧随其后）"),
          ("SC64SS_VPAK_LEN", const("VPAK_LEN"), "虚拟记忆卡镜像大小"),
          ("SC64SS_VPAK_CRC_PI", const("VPAK_CRC_PI"), "记忆卡分块 CRC 表（每块一个字，由菜单启动时计算）"),
          ("SC64SS_VPAK_CTL_PI", const("VPAK_CTL_PI"), "借用模式记忆卡控制块（菜单先写入“VPK1”标记，再清零其余内容）"),
          ("SC64SS_MONITOR_PI", const("MONITOR_PI"), "借用模式监视器的卡带 PI 地址（原位运行）"),
          ("SC64SS_MONITOR_LEN", const("MONITOR_LEN"), "监视器预留空间大小"),
          ("SC64SS_STASH_PI", const("STASH_PI"), "借用模式 hook 所在区域暂存区的卡带 PI 地址"),
          ("SC64SS_STASH_LEN", const("STASH_LEN"), "暂存区大小"),
          ("SC64SS_CTX_PI", const("CTX_PI"), "借用模式下监视器使用的已加载存档 CPU 上下文"),
          ("SC64SS_STATE_SLOT_LEN_B", const("STATE_SLOT_LEN_B"), "借用模式单个存档槽的步长"),
          ("SC64SS_STATE_IMAGE_LEN_B", const("STATE_IMAGE_LEN_B"), "借用模式 RAM 镜像大小（全部 8 MiB）"),
          ("SC64SS_SD_TABLE_OFF_B", const("SD_TABLE_OFF_B"), "借用模式槽位内运行表的偏移"),
          ("SC64SS_SD_FILE_SECTORS_B", const("SD_FILE_SECTORS_B"), "借用模式存档文件扇区数"),
          ("SC64SS_SHOT_TABLE_PI", const("SHOT_TABLE_PI"), "截图文件运行表"),
          ("SC64SS_SHOT_HDR_PI", const("SHOT_HDR_PI"), "截图文件头部块（4 KiB）"),
          ("SC64SS_SHOT_HDR_SECTORS", const("SHOT_HDR_SECTORS"), "头部块扇区数"),
          ("SC64SS_SHOT_ENTRIES_MAX", const("SHOT_ENTRIES_MAX"), "头部块可记录的截图数量"),
          ("SC64SS_SD_MAGIC_SHOT", const("SD_MAGIC_SHOT"), "新截图文件标记“SHFR”"),
          ("SC64SS_SLOT_MAPS_PI", const("SLOT_MAPS_PI"), "存储卡槽扇区映射表（菜单启动时写入）"),
          ("SC64SS_SLOT_MAPS_LEN", const("SLOT_MAPS_LEN"), "映射表大小"),
          ("SC64SS_SLOT_INDEX_PI", const("SLOT_INDEX_PI"), "存储卡槽索引（菜单启动时写入）"),
          ("SC64SS_SLOT_SCRATCH_PI", const("SLOT_SCRATCH_PI"), "供面板读取文件头部的暂存区（16 KiB）"),
          ("SC64SS_CARD_SLOTS_MAX", const("CARD_SLOTS_MAX"), "游戏可列出的最大存储卡槽数"),
          ("SC64SS_CN_FONT_PI", const("SS_CN_FONT_PI"), "生成的面板中文字库在卡带 SDRAM 中的地址"),
          ("SC64SS_CD_STAGING_PI", const("CD_STAGING_PI"), "卡带直连模式：卡带闪存中的暂存副本（块 0）"),
          ("SC64SS_CD_MAPS_PI", const("CD_MAPS_PI"), "卡带直连模式：闪存中的槽位映射表（块 1）"),
          ("SC64SS_CD_SHOT_TABLE_PI", const("CD_SHOT_TABLE_PI"), "卡带直连模式：闪存中的截图文件运行表"),
          ("SC64SS_CD_INDEX_PI", const("CD_INDEX_PI"), "卡带直连模式：闪存中的初始槽位索引"),
          ("SC64SS_CD_SHOT_HDR_PI", const("CD_SHOT_HDR_PI"), "卡带直连模式：闪存中的初始截图头部"),
          ("SC64SS_CD_SCRATCH_TABLE_PI", const("CD_SCRATCH_TABLE_PI"), "卡带直连模式：闪存中的 FreeCam 临时文件运行表"),
          ("SC64SS_CD_SCRATCH_N", const("CD_SCRATCH_N"), "卡带直连模式：临时文件的标记槽位编号"),
          ("SC64SS_CD_CN_FONT_PI", const("SS_CN_FONT_PI_CD"), "卡带直连模式下，扩展闪存暂存区中的面板中文字库地址"),
          ("SC64SS_CD_MONITOR_PI", const("CD_MONITOR_PI"), "卡带借用模式：闪存中的监视器驻留区（16 KiB）"),
          ("SC64SS_CD_STASH_INFO_PI", const("CD_STASH_INFO_PI"), "卡带借用模式：“STSH”、暂存文件首扇区及扇区数"),
          ("SC64SS_CD_CTX_PI", const("CD_CTX_PI"), "卡带借用模式：数据缓冲区中的读档收尾上下文"),
          ("SC64SS_CD_CFG_MIRROR_PI", const("CD_CFG_MIRROR_PI"), "卡带直连模式：数据缓冲区中的配置镜像（192 字节，其后为标志字）")]

with open("hook_blob.c", "w", encoding="utf-8", newline="\n") as f:
    f.write("/* 由 src/boot/hook/build.sh 自动生成，请勿编辑。\n")
    f.write(" * SC64SS 即时存档 hook blob；基址 0x807D0000，大小 %d 字节。 */\n\n" % size)
    f.write("#include <stdint.h>\n#include \"hook_blob.h\"\n\n")
    f.write("const uint32_t sc64ss_hook_blob[] __attribute__((aligned(16))) = {\n")
    for i in range(0, len(words), 6):
        f.write("    " + ", ".join("0x%08X" % w for w in words[i:i+6]) + ",\n")
    f.write("};\n\nconst uint32_t sc64ss_hook_blob_size = %d;\n" % size)
    for name, addr, ws in frags:
        f.write("\n/* 借用模式：向量页片段，地址 0x%08X（%d 字） */\n" % (addr, len(ws)))
        f.write("const uint32_t %s[] = {\n" % name)
        for i in range(0, len(ws), 6):
            f.write("    " + ", ".join("0x%08X" % w for w in ws[i:i+6]) + ",\n")
        f.write("};\nconst uint32_t %s_words = %d;\n" % (name, len(ws)))
    f.write("\n/* 借用模式：位于卡带 SC64SS_MONITOR_PI 地址并原位运行的监视器 */\n")
    f.write("const uint32_t sc64ss_monitor_blob[] __attribute__((aligned(16))) = {\n")
    for i in range(0, len(monitor), 6):
        f.write("    " + ", ".join("0x%08X" % w for w in monitor[i:i+6]) + ",\n")
    f.write("};\nconst uint32_t sc64ss_monitor_blob_size = %d;\n" % (4 * len(monitor)))
    # 寄存器暂存区位于 0x2A8 的监视器（供自身代码位于 0x000..0x07F 的游戏使用）仅在保存/恢复指令的立即数上与主版本不同：
    # 将不同的指令字记录为（索引、数值）对，由菜单应用到 blob 副本中（若为 74 个指令字保存完整第二份 blob，会额外占用菜单镜像 12.8 KiB）。
    if len(monitor_hi) != len(monitor):
        sys.exit("monitor_hi.bin 与 monitor.bin 长度不同")
    pairs = [(i, monitor_hi[i]) for i in range(len(monitor)) if monitor_hi[i] != monitor[i]]
    f.write("\n/* 寄存器暂存区位于 0x2A8 的监视器：差异指令字（索引、数值） */\n")
    f.write("const uint32_t sc64ss_monitor_hi_patch[] = {\n")
    for i, v in pairs:
        f.write("    %d, 0x%08X,\n" % (i, v))
    f.write("};\nconst uint32_t sc64ss_monitor_hi_patch_pairs = %d;\n" % len(pairs))
    f.write("\n/* 卡带直连模式：供 64 MiB ROM 使用的 hook64 blob（%d 字节；暂存于卡带闪存） */\n" % hook64_size)
    f.write("const uint32_t sc64ss_hook64_blob[] __attribute__((aligned(16))) = {\n")
    for i in range(0, len(hook64), 6):
        f.write("    " + ", ".join("0x%08X" % w for w in hook64[i:i+6]) + ",\n")
    if not hook64:
        f.write("    0,\n")
    f.write("};\nconst uint32_t sc64ss_hook64_blob_size = %d;\n" % hook64_size)
    f.write("\n/* 卡带借用布局：链接到闪存表所在块的监视器（%d 字节） */\n" % (4 * len(monitor64)))
    f.write("const uint32_t sc64ss_monitor64_blob[] __attribute__((aligned(16))) = {\n")
    for i in range(0, len(monitor64), 6):
        f.write("    " + ", ".join("0x%08X" % w for w in monitor64[i:i+6]) + ",\n")
    if not monitor64:
        f.write("    0,\n")
    f.write("};\nconst uint32_t sc64ss_monitor64_blob_size = %d;\n" % (4 * len(monitor64)))
    for name, addr, ws in frags64:
        f.write("\n/* 卡带借用布局：向量页片段，地址 0x%08X（%d 字） */\n" % (addr, len(ws)))
        f.write("const uint32_t %s[] = {\n" % name)
        for i in range(0, len(ws), 6):
            f.write("    " + ", ".join("0x%08X" % w for w in ws[i:i+6]) + ",\n")
        f.write("};\nconst uint32_t %s_words = %d;\n" % (name, len(ws)))
    if not frags64:
        for name in ("sc64ss_lowpage64_0f0", "sc64ss_lowpage64_110", "sc64ss_lowpage64_130", "sc64ss_lowpage64_1dc", "sc64ss_lowpage64_360"):
            f.write("const uint32_t %s[] = { 0 };\nconst uint32_t %s_words = 0;\n" % (name, name))
    f.write("\n/* 备用向量页布局：使用备用安装器版本的监视器（%d 字节） */\n" % (4 * len(monitor64b)))
    f.write("const uint32_t sc64ss_monitor64b_blob[] __attribute__((aligned(16))) = {\n")
    for i in range(0, len(monitor64b), 6):
        f.write("    " + ", ".join("0x%08X" % w for w in monitor64b[i:i+6]) + ",\n")
    if not monitor64b:
        f.write("    0,\n")
    f.write("};\nconst uint32_t sc64ss_monitor64b_blob_size = %d;\n" % (4 * len(monitor64b)))
    for name, addr, ws in frags64b:
        f.write("\n/* 备用向量页布局：地址 0x%08X 的片段（%d 字） */\n" % (addr, len(ws)))
        f.write("const uint32_t %s[] = {\n" % name)
        for i in range(0, len(ws), 6):
            f.write("    " + ", ".join("0x%08X" % w for w in ws[i:i+6]) + ",\n")
        f.write("};\nconst uint32_t %s_words = %d;\n" % (name, len(ws)))
    if not frags64b:
        for name in FRAGS64B_NAMES:
            f.write("const uint32_t %s[] = { 0 };\nconst uint32_t %s_words = 0;\n" % (name, name))
with open("hook_blob.h", "w", encoding="utf-8", newline="\n") as f:
    f.write("/* 由 src/boot/hook/build.sh 自动生成，请勿编辑。 */\n")
    f.write("#ifndef HOOK_BLOB_H__\n#define HOOK_BLOB_H__\n\n#include <stdint.h>\n\n")
    f.write("#define SC64SS_HOOK_ADDRESS (0x807D0000UL)\n")
    f.write("#define SC64SS_HOOK_DEV (0)\n")
    f.write("#define SC64SS_HOOK_CFG_OFFSET (0x%XUL)   /* blob 中 hook_cfg 的偏移 */\n" % cfg_off)
    f.write("#define SC64SS_HOOK_CFG_MAGIC (0x43464731UL)\n")
    f.write("#define SC64SS_HOOK_CFG_WORDS (48)\n\n")
    f.write("/* 与 hook.c 共用的卡带 SDRAM 布局 */\n")
    for name, val, what in layout:
        f.write("#define %s (0x%XUL)   /* %s */\n" % (name, val, what))
    f.write("#define SC64SS_HOOK_STAGING_LEN (0x20000UL)\n")
    f.write("#define SC64SS_HOOK64_CFG_OFFSET (0x%XUL)   /* 卡带直连 blob 中 hook_cfg 的偏移 */\n" % hook64_cfg)
    f.write("#define SC64SS_HOOK64_PRESENT (%d)   /* 1 表示已将卡带直连 blob 编入菜单 */\n\n" % (1 if hook64 else 0))
    f.write("extern const uint32_t sc64ss_hook64_blob[];\n")
    f.write("extern const uint32_t sc64ss_hook64_blob_size;\n")
    f.write("#define SC64SS_HOOK64_CB_PRESENT (%d)   /* 1 表示已包含卡带借用监视器和片段 */\n" % (1 if monitor64 else 0))
    f.write("extern const uint32_t sc64ss_monitor64_blob[];\nextern const uint32_t sc64ss_monitor64_blob_size;\n")
    for name in ("sc64ss_lowpage64_0f0", "sc64ss_lowpage64_110", "sc64ss_lowpage64_130", "sc64ss_lowpage64_1dc", "sc64ss_lowpage64_360"):
        f.write("extern const uint32_t %s[];\nextern const uint32_t %s_words;\n" % (name, name))
    f.write("#define SC64SS_HOOK64_ALT_PRESENT (%d)   /* 1 表示已包含备用向量页布局（引擎位于 0x360，门控位于 0x200） */\n" % (1 if monitor64b else 0))
    f.write("extern const uint32_t sc64ss_monitor64b_blob[];\nextern const uint32_t sc64ss_monitor64b_blob_size;\n")
    for name in FRAGS64B_NAMES:
        f.write("extern const uint32_t %s[];\nextern const uint32_t %s_words;\n" % (name, name))
    f.write("\n")
    f.write("extern const uint32_t sc64ss_hook_blob[];\n")
    f.write("extern const uint32_t sc64ss_hook_blob_size;\n\n")
    f.write("/* 借用 RAM 模式（lowpage.S、monitor.S） */\n")
    for name, addr, ws in frags:
        f.write("#define %s_ADDRESS (0x%08XUL)\n" % (name.upper(), addr))
        f.write("extern const uint32_t %s[];\nextern const uint32_t %s_words;\n" % (name, name))
    f.write("extern const uint32_t sc64ss_monitor_blob[];\nextern const uint32_t sc64ss_monitor_blob_size;\n")
    f.write("extern const uint32_t sc64ss_monitor_hi_patch[];   /*（索引、数值）对：暂存区位于 0x2A8 的版本 */\n")
    f.write("extern const uint32_t sc64ss_monitor_hi_patch_pairs;\n\n")
    f.write("#endif\n")
print("已生成 hook_blob.c / hook_blob.h")
EOF
