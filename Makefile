PROJECT_NAME = N64FlashcartMenu

.DEFAULT_GOAL := all

SOURCE_DIR = src
ASSETS_DIR = assets
FILESYSTEM_DIR = filesystem
BUILD_DIR = build
OUTPUT_DIR = output
SD_ROOT_DIR ?= sd目录
PYTHON ?= python3

# uncomment the following line to support preview API's in libDragon.
# LIBDRAGON_PREVIEW = 2

MENU_VERSION ?= "Preview release"
BUILD_TIMESTAMP = "$(shell TZ='UTC' date "+%Y-%m-%d %H:%M:%S %:z")"
LOW_SD_SPACE_THRESHOLD_BYTES ?= 104857600

include $(N64_INST)/include/n64.mk

N64_ROM_SAVETYPE = none
N64_ROM_RTC = 1
N64_ROM_REGIONFREE = 1
N64_ROM_REGION = E
N64_ROM_EXPANSIONPAK = recommended

# SC64SS: ROM autoload compiled in, as on upstream's develop branch; the Fast Reboot setting goes with it
FLAGS ?= -DFEATURE_AUTOLOAD_ROM_ENABLED

N64_CFLAGS += -iquote $(SOURCE_DIR) -iquote $(ASSETS_DIR) -I $(SOURCE_DIR)/libs -isystem $(SOURCE_DIR)/libs/miniz \
	-DLOW_SD_SPACE_THRESHOLD_BYTES=$(LOW_SD_SPACE_THRESHOLD_BYTES) -flto=auto $(FLAGS)

SRCS = \
	main.c \
	boot/boot.c \
	boot/cheats.c \
	boot/hook_blob.c \
	boot/cic.c \
	boot/reboot.S \
	flashcart/64drive/64drive_ll.c \
	flashcart/64drive/64drive.c \
	flashcart/flashcart_utils.c \
	flashcart/ed64/ed64_proseries.c \
	flashcart/ed64/ed64_vseries.c \
	flashcart/ed64/ed64_vseries_ll.c \
	flashcart/ed64/ed64_xseries.c \
	flashcart/ed64/ed64_xseries_ll.c \
	flashcart/ed64/ed64_pseudo_state.c \
	flashcart/flashcart.c \
	flashcart/sc64/sc64_ll.c \
	flashcart/sc64/sc64.c \
	libs/libspng/spng/spng.c \
	libs/miniz/miniz_tdef.c \
	libs/miniz/miniz_tinfl.c \
	libs/miniz/miniz_zip.c \
	libs/miniz/miniz.c \
	libs/tjpgd/tjpgd.c \
	menu/ini_parser.c \
	menu/actions.c \
	menu/shadow_cpak.c \
	menu/audio_player.c \
	menu/bookkeeping.c \
	menu/cart_load.c \
	menu/datel_codes.c \
	menu/disk_info.c \
	menu/gameinfo.c \
	menu/fonts.c \
	menu/labels_db.c \
	menu/mp2_audio.c \
	menu/mpegps.c \
	menu/text_utils.c \
	menu/hdmi.c \
	menu/id3_parser.c \
	menu/jpeg_decoder.c \
	menu/menu.c \
	menu/path.c \
	menu/png_decoder.c \
	menu/rom_info.c \
	menu/rom_patches/common.c \
	menu/rom_patches/ips.c \
	menu/rom_patches/bps.c \
	menu/rom_patches/ups.c \
	menu/rom_patches/aps.c \
	menu/rom_patches/xdelta.c \
	menu/ss_cn_font.c \
	menu/settings.c \
	menu/sound.c \
	menu/zip_entry_count.c \
	menu/ui_components/background.c \
	menu/ui_components/boxart.c \
	menu/ui_components/common.c \
	menu/ui_components/context_menu.c \
	menu/ui_components/file_info.c \
	menu/ui_components/file_list.c \
	menu/ui_components/tabs.c \
	menu/usb_comm.c \
	menu/views/browser.c \
	menu/views/credits.c \
	menu/views/datel_code_editor.c \
	menu/views/error.c \
	menu/views/extract_file.c \
	menu/views/fault.c \
	menu/views/file_info.c \
	menu/views/history_favorites.c \
	menu/views/image_viewer.c \
	menu/views/text_viewer.c \
	menu/views/load_disk.c \
	menu/views/load_emulator.c \
	menu/views/load_rom.c \
	menu/views/load_rom_patch.c \
	menu/views/hotkeys.c \
	menu/views/virtual_pak.c \
	menu/views/music_player.c \
	menu/views/view_video_player.c \
	menu/views/startup.c \
	menu/views/system_info.c \
	menu/views/settings_editor.c \
	menu/views/rtc.c \
	menu/views/flashcart_info.c \
	menu/views/cpakfs_manager.c \
	menu/views/cpak_dump_info.c \
	menu/views/cpak_note_dump_info.c \
	utils/cpakfs_utils.c \
	utils/fs.c \
	utils/utf_converter.c \

FONTS = \
	default.ttf

# Non-default fonts are SD-card assets, not part of the ROM filesystem.
# Output names use the font's own name (UTF-8 Chinese file names).
EXTERNAL_FONT_MAP := \
	Firple-Bold.ttf:Firple粗体.font64 \
	FZG_CN.ttf:破晓像素.font64 \
	hanyixiaosong.ttf:汉仪小松备忘录简.font64 \
	SourceHanSansHWHC-VF.ttf:思源黑体香港HW-VF.font64 \
	WenQuanYi.ttf:文泉驿点阵宋体12px.font64

EXTERNAL_FONTS := $(foreach m,$(EXTERNAL_FONT_MAP),$(firstword $(subst :, ,$(m))))
EXTERNAL_FONT_OUTPUTS := $(foreach m,$(EXTERNAL_FONT_MAP),$(addprefix $(SD_ROOT_DIR)/menu/fonts/,$(lastword $(subst :, ,$(m)))))
EXTERNAL_FONT_DEPS := tools/font_size.py $(ASSETS_DIR)/fonts/default.ttf $(ASSETS_DIR)/fonts/charset.txt
EXTERNAL_FONT_FLAGS := --compress 1 --outline 1 --charset $(ASSETS_DIR)/fonts/charset.txt --ellipsis 2026,1

SOUNDS_WAV = \
	cursorsound.wav \
	back.wav \
	enter.wav \
	error.wav \
	settings.wav

SOUNDS_XM ?=

OBJS = $(addprefix $(BUILD_DIR)/, $(addsuffix .o,$(basename $(SRCS))))
MINIZ_OBJS = $(filter $(BUILD_DIR)/libs/miniz/%.o,$(OBJS))
SPNG_OBJS = $(filter $(BUILD_DIR)/libs/libspng/%.o,$(OBJS))
DEPS = $(OBJS:.o=.d)

FILESYSTEM = \
	$(addprefix $(FILESYSTEM_DIR)/, $(notdir $(FONTS:%.ttf=%.font64))) \
	$(FILESYSTEM_DIR)/menu/gameinfo.db \
	$(addprefix $(FILESYSTEM_DIR)/menu/sounds/, $(notdir $(SOUNDS_WAV:%.wav=%.wav64))) \
	$(addprefix $(FILESYSTEM_DIR)/menu/sounds/, $(notdir $(SOUNDS_XM:%.xm=%.xm64))) \
	$(addprefix $(FILESYSTEM_DIR)/menu/sprites/, $(notdir $(IMAGES:%.png=%.sprite)))

$(MINIZ_OBJS): N64_CFLAGS+=-Wno-unused-function -fcompare-debug-second
$(SPNG_OBJS): N64_CFLAGS+=-DSPNG_USE_MINIZ -fcompare-debug-second
#$(FILESYSTEM_DIR)/default_8M.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/cn_8M.txt --ellipsis 2026,1
$(FILESYSTEM_DIR)/default.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/charset.txt --ellipsis 2026,1
#$(FILESYSTEM_DIR)/SourceHanSansHWHC-VF.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/cn.txt --ellipsis 2026,1
#$(FILESYSTEM_DIR)/WenQuanYi_12px.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/cn.txt --ellipsis 2026,1
#$(FILESYSTEM_DIR)/WenQuanYi_15px.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/cn.txt --ellipsis 2026,1
#$(FILESYSTEM_DIR)/hanyixiaosong.font64: MKFONT_FLAGS+=--compress 1 --outline 1 --size 13 --charset $(ASSETS_DIR)/fonts/cn.txt --ellipsis 2026,1
$(FILESYSTEM_DIR)/menu/sounds/%.wav64: AUDIOCONV_FLAGS=--wav-compress 1

$(@info $(shell mkdir -p ./$(FILESYSTEM_DIR) &> /dev/null))

$(FILESYSTEM_DIR)/%.font64: $(ASSETS_DIR)/fonts/%.ttf
	@echo "    [FONT] $@"
	@$(N64_MKFONT) $(MKFONT_FLAGS) -o $(FILESYSTEM_DIR) "$<"

EXTERNAL_FONT_BUILD = @echo "    [FONT SD] $(SD_ROOT_DIR)/menu/fonts/$(2)"; \
	set -e; \
	mkdir -p "$(SD_ROOT_DIR)/menu/fonts"; \
	tmpdir=$$(mktemp -d); \
	trap 'rm -rf "$$tmpdir"' EXIT; \
	font_size=$$($(PYTHON) tools/font_size.py --reference $(ASSETS_DIR)/fonts/default.ttf --font "$(ASSETS_DIR)/fonts/$(1)" --charset $(ASSETS_DIR)/fonts/charset.txt --base-size 13); \
	echo "      normalized size: $$font_size"; \
	$(N64_MKFONT) $(EXTERNAL_FONT_FLAGS) --size "$$font_size" -o "$$tmpdir" "$(ASSETS_DIR)/fonts/$(1)"; \
	mv "$$tmpdir/$(1:.ttf=.font64)" "$(SD_ROOT_DIR)/menu/fonts/$(2)"

$(SD_ROOT_DIR)/menu/fonts/Firple粗体.font64: $(ASSETS_DIR)/fonts/Firple-Bold.ttf $(EXTERNAL_FONT_DEPS)
	$(call EXTERNAL_FONT_BUILD,Firple-Bold.ttf,Firple粗体.font64)

$(SD_ROOT_DIR)/menu/fonts/破晓像素.font64: $(ASSETS_DIR)/fonts/FZG_CN.ttf $(EXTERNAL_FONT_DEPS)
	$(call EXTERNAL_FONT_BUILD,FZG_CN.ttf,破晓像素.font64)

$(SD_ROOT_DIR)/menu/fonts/汉仪小松备忘录简.font64: $(ASSETS_DIR)/fonts/hanyixiaosong.ttf $(EXTERNAL_FONT_DEPS)
	$(call EXTERNAL_FONT_BUILD,hanyixiaosong.ttf,汉仪小松备忘录简.font64)

$(SD_ROOT_DIR)/menu/fonts/思源黑体香港HW-VF.font64: $(ASSETS_DIR)/fonts/SourceHanSansHWHC-VF.ttf $(EXTERNAL_FONT_DEPS)
	$(call EXTERNAL_FONT_BUILD,SourceHanSansHWHC-VF.ttf,思源黑体香港HW-VF.font64)

$(SD_ROOT_DIR)/menu/fonts/文泉驿点阵宋体12px.font64: $(ASSETS_DIR)/fonts/WenQuanYi.ttf $(EXTERNAL_FONT_DEPS)
	$(call EXTERNAL_FONT_BUILD,WenQuanYi.ttf,文泉驿点阵宋体12px.font64)

$(FILESYSTEM_DIR)/menu/sounds/%.wav64: $(ASSETS_DIR)/sounds/%.wav
	@echo " [AUDIO WAV] $@"
	@mkdir -p $(dir $@)
	@$(N64_AUDIOCONV) $(AUDIOCONV_FLAGS) -o $(dir $@) "$<"

$(FILESYSTEM_DIR)/menu/gameinfo.db: $(ASSETS_DIR)/gameinfo.db
	@echo " [DATA] $@"
	@mkdir -p $(dir $@)
	@cp "$<" "$@"

$(FILESYSTEM_DIR)/menu/sounds/%.xm64: $(ASSETS_DIR)/sounds/%.xm
	@echo " [AUDIO XM] $@"
	@mkdir -p $(dir $@)
	@$(N64_AUDIOCONV) $(AUDIOCONV_FLAGS) -o $(dir $@) "$<"

$(FILESYSTEM_DIR)/menu/sprites/%.sprite: $(ASSETS_DIR)/images/%.png
	@echo " [SPRITE] $@"
	@mkdir -p $(dir $@)
	@$(N64_MKSPRITE) $(MKSPRITE_FLAGS) -o $(dir $@) "$<"

$(BUILD_DIR)/$(PROJECT_NAME).dfs: $(FILESYSTEM)

$(BUILD_DIR)/menu/views/credits.o: .FORCE
$(BUILD_DIR)/menu/views/credits.o: N64_CFLAGS+=-DMENU_VERSION=\"$(MENU_VERSION)\" -DBUILD_TIMESTAMP=\"$(BUILD_TIMESTAMP)\"
# SC64SS: the save states release and the base version for the Menu information screen, when the version carries them (a build without the -ss suffix, CI's, gets the screen's own fallback)
$(BUILD_DIR)/menu/views/credits.o: FLAGS+=$(if $(findstring -ss,$(MENU_VERSION)),-DSC64SS_RELEASE=\"$(lastword $(subst -ss, ,$(MENU_VERSION)))\" -DSC64SS_BASE=\"$(firstword $(subst -ss, ,$(MENU_VERSION)))\",)

$(BUILD_DIR)/$(PROJECT_NAME).elf: $(OBJS)

disassembly: $(BUILD_DIR)/$(PROJECT_NAME).elf
	@$(N64_OBJDUMP) -S $< > $(BUILD_DIR)/$(PROJECT_NAME).lst
.PHONY: disassembly

$(PROJECT_NAME).z64: N64_ROM_TITLE=$(PROJECT_NAME)
$(PROJECT_NAME).z64: N64_ROM_METADATA=metadata/metadata.ini
$(PROJECT_NAME).z64: $(BUILD_DIR)/$(PROJECT_NAME).dfs

$(@info $(shell mkdir -p ./$(OUTPUT_DIR) &> /dev/null))

$(OUTPUT_DIR)/$(PROJECT_NAME).n64: $(PROJECT_NAME).z64
	@mv $< $@

64drive: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
	@cp $< $(OUTPUT_DIR)/menu.bin
.PHONY: 64drive

ed64: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
	@cp $< $(OUTPUT_DIR)/OS64.v64
.PHONY: ed64

ed64-clone: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
	@cp $< $(OUTPUT_DIR)/OS64P.v64
.PHONY: ed64-clone

sc64: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
	@cp $< $(OUTPUT_DIR)/sc64menu.n64
.PHONY: sc64

all: $(OUTPUT_DIR)/$(PROJECT_NAME).n64 64drive ed64 ed64-clone sc64 fonts
.PHONY: all

fonts: $(EXTERNAL_FONT_OUTPUTS)
.PHONY: fonts

clean:
	@rm -f ./$(FILESYSTEM)
	@if [ -d "./$(FILESYSTEM_DIR)/menu" ]; then find "./$(FILESYSTEM_DIR)/menu" -type d -empty -delete; fi
	@rm -rf ./$(BUILD_DIR) ./$(OUTPUT_DIR)
.PHONY: clean

format:
	@find ./$(SOURCE_DIR) \
		-path \./$(SOURCE_DIR)/libs -prune \
		-o -iname *.c -print \
		-o -iname *.h -print \
		| xargs clang-format -i

run: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
ifeq ($(OS),Windows_NT)
	./localdeploy.bat
else
	./remotedeploy.sh
endif
.PHONY: run

run-debug: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
ifeq ($(OS),Windows_NT)
	./localdeploy.bat /d
else
	./remotedeploy.sh -d
endif
.PHONY: run-debug

run-debug-reboot: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
ifeq ($(OS),Windows_NT)
	./localdeploy.bat /dr
else
	./remotedeploy.sh -dr
endif
.PHONY: run-debug-reboot

run-debug-upload: $(OUTPUT_DIR)/$(PROJECT_NAME).n64
ifeq ($(OS),Windows_NT)
	./localdeploy.bat /dur
else
	./remotedeploy.sh -dur
endif
.PHONY: run-debug-upload

# test:
#   TODO: run tests

.FORCE:

-include $(DEPS)
