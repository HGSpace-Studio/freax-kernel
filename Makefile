CROSS       ?= $(HOME)/.local/x86_64-elf/bin/x86_64-elf-
CC          := $(CROSS)gcc
CROSS_CXX   := $(shell command -v "$(CROSS)g++" 2>/dev/null)
CXX         := $(if $(CROSS_CXX),$(CROSS_CXX),g++)
LD          := $(CROSS)ld
OBJCOPY     := $(CROSS)objcopy
OBJDUMP     := $(CROSS)objdump
NASM        ?= nasm

BUILD_DIR   := build
OBJ_DIR     := $(BUILD_DIR)/obj
GEN_DIR     := include/generated
GEN_CONFIG  := $(GEN_DIR)/autoconf.h
IMAGE       := freax.img
KERNEL_ELF  := $(BUILD_DIR)/freax.elf

BUILD_COMMIT ?= fx-local

CFLAGS      := -std=gnu11 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
               -DFREAX_BUILD_COMMIT=\"$(BUILD_COMMIT)\" \
               -mno-red-zone -mcmodel=kernel -mno-mmx -mno-sse -mno-sse2 \
               -fno-omit-frame-pointer -mno-80387 -mno-fp-ret-in-387 \
               -Wall -Wextra -Werror -Wno-unused-parameter \
               -Wno-address-of-packed-member \
               -O2 -g -MMD -MP -fno-asynchronous-unwind-tables \
               -Iinclude -Iinclude/uapi -I$(GEN_DIR) -Iarch/x86_64/include -Ithird_party/uacpi/include -Idrivers/acpi -DUACPI_OVERRIDE_TYPES

LDFLAGS     := -nostdlib -z max-page-size=0x1000 -T arch/x86_64/boot/linker.ld

SRC_DIRS    := arch init kernel mm lib fs block net drivers security ipc crypto
EXIST_DIRS  := $(wildcard $(SRC_DIRS))
CSOURCES    := $(shell find $(EXIST_DIRS) -name '*.c' 2>/dev/null)
SSOURCES    := $(shell find $(EXIST_DIRS) -name "*.S" 2>/dev/null | grep -v trampoline16)
CPP_SOURCES := $(filter-out drivers/net/realwifi/wifi.cpp,$(wildcard drivers/net/realwifi/*.cpp)) \
               drivers/net/realwifi.cpp drivers/net/realwifi_crypto.cpp \
               $(wildcard fs/ntfs/*.cpp) \
               $(wildcard fs/ext4/*.cpp) \
               $(wildcard fs/iso9660/*.cpp) \
               $(wildcard drivers/acpi/*.cpp)
COBJS       := $(patsubst %.c,$(OBJ_DIR)/%.o,$(CSOURCES))
SOBJS       := $(patsubst %.S,$(OBJ_DIR)/%.o,$(SSOURCES))
CPPOBJS     := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(CPP_SOURCES))
UACPI_DIR   := third_party/uacpi
UACPI_SOURCES := $(wildcard $(UACPI_DIR)/source/*.c)
UACPI_OBJS  := $(patsubst %.c,$(OBJ_DIR)/%.o,$(UACPI_SOURCES))
OBJS        := $(COBJS) $(SOBJS) $(CPPOBJS) $(UACPI_OBJS)
DEPS        := $(OBJS:.o=.d)

CXXFLAGS    := -std=gnu++20 -ffreestanding -fno-exceptions -fno-rtti \
               -fno-stack-protector -fno-pic -fno-pie -mno-red-zone \
               -mcmodel=kernel -mno-mmx -mno-sse -mno-sse2 -mno-80387 \
               -mno-fp-ret-in-387 -fno-asynchronous-unwind-tables \
               -fno-unwind-tables -fno-threadsafe-statics -fno-use-cxa-atexit \
               -Wall -Wextra -Wno-unused-parameter -O2 -g -MMD -MP -nostdinc \
               -DUACPI_OVERRIDE_TYPES -Idrivers/acpi -Icompat/cpp/include -Idrivers/net/realwifi -Ifs/ntfs -Ifs/ext4 -Ifs/iso9660 -Iinclude \
               -Iinclude/uapi -I$(GEN_DIR) -Iarch/x86_64/include -I$(UACPI_DIR)/include

all: $(KERNEL_ELF) image

$(GEN_CONFIG): Kconfig scripts/kconfig.py
	@mkdir -p $(GEN_DIR)
	@python3 scripts/kconfig.py . oldconfig

MODULE_KEY  ?= $(BUILD_DIR)/module_signing_key.pem
export MODULE_KEY
MODULE_PUB  := $(GEN_DIR)/module_pubkey.h
SHA512_K    := $(GEN_DIR)/sha512_k.h
MODULE_UNSIGNED := $(BUILD_DIR)/modules/hellomod.unsigned.ko
MODULE_HOLD_UNSIGNED := $(BUILD_DIR)/modules/holdmod.unsigned.ko
MODULE_POLICY := $(GEN_DIR)/module_unload_policy.h
MODULE_CFLAGS := -std=gnu11 -ffreestanding -fno-stack-protector -fno-pic \
                 -fno-pie -mno-red-zone -mcmodel=large -mno-mmx -mno-sse \
                 -mno-sse2 -mno-80387 -mno-fp-ret-in-387 -O2 \
                 -fno-asynchronous-unwind-tables -Iinclude -Iinclude/uapi \
                 -I$(GEN_DIR) -Iarch/x86_64/include

ifeq ($(MODULE_KEY),$(BUILD_DIR)/module_signing_key.pem)
$(MODULE_KEY): tools/sign_module.py
	@python3 tools/sign_module.py keygen --key $@
endif

$(MODULE_PUB): $(MODULE_KEY) tools/sign_module.py FORCE_MODULE_KEY
	@python3 tools/sign_module.py init --key $(MODULE_KEY) --header $@

FORCE_MODULE_KEY:

$(SHA512_K): tools/gen_sha512_constants.py
	@mkdir -p $(GEN_DIR)
	@python3 $< $@

$(OBJ_DIR)/kernel/module/signature.o: $(MODULE_PUB) $(SHA512_K)

$(MODULE_UNSIGNED): usr/mods/hellomod.c Makefile
	@mkdir -p $(dir $@)
	@$(CC) $(MODULE_CFLAGS) -MMD -MP -c $< -o $@

$(MODULE_HOLD_UNSIGNED): usr/mods/holdmod.c Makefile
	@mkdir -p $(dir $@)
	@$(CC) $(MODULE_CFLAGS) -MMD -MP -c $< -o $@

$(MODULE_POLICY): $(MODULE_UNSIGNED) $(MODULE_HOLD_UNSIGNED) tools/gen_module_unload_policy.py
	@python3 tools/gen_module_unload_policy.py $(MODULE_UNSIGNED) $(MODULE_HOLD_UNSIGNED) $@

$(OBJ_DIR)/kernel/module/module.o: $(MODULE_POLICY)

defconfig:
	@python3 scripts/kconfig.py . defconfig
	@echo "defconfig written to .config"

menuconfig: defconfig
	@echo "edit .config then run 'make oldconfig'"

oldconfig:
	@python3 scripts/kconfig.py . oldconfig

$(OBJ_DIR)/%.o: %.c $(GEN_CONFIG)
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.S $(GEN_CONFIG)
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.cpp $(GEN_CONFIG)
	@mkdir -p $(dir $@)
	@$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/$(UACPI_DIR)/%.o: $(UACPI_DIR)/%.c $(GEN_CONFIG)
	@mkdir -p $(dir $@)
	@$(CC) $(filter-out -Werror,$(CFLAGS)) -DUACPI_OVERRIDE_TYPES -Idrivers/acpi -I$(UACPI_DIR)/include -c $< -o $@

USER_HDR    := $(GEN_DIR)/user_image.h
USER_SRCS   := usr/start.S usr/hello.c usr/user.ld tools/mkuserblob.py

$(USER_HDR): $(USER_SRCS)
	@mkdir -p $(GEN_DIR)
	@python3 tools/mkuserblob.py --format elf --carray --name freax_user_image \
	    --out $(USER_HDR) usr/start.S usr/hello.c

$(OBJ_DIR)/kernel/user.o: $(USER_HDR)

TRAMP_ELF   := $(BUILD_DIR)/trampoline.elf
TRAMP_BIN   := $(BUILD_DIR)/trampoline.bin
TRAMP_HDR   := $(GEN_DIR)/trampoline_blob.h

$(BUILD_DIR)/trampoline16.o: arch/x86_64/kernel/trampoline16.S
	@mkdir -p $(dir $@)
	@$(CC) -c -o $@ $<

$(TRAMP_ELF): $(BUILD_DIR)/trampoline16.o arch/x86_64/kernel/trampoline.ld
	@$(LD) -T arch/x86_64/kernel/trampoline.ld -o $@ $(BUILD_DIR)/trampoline16.o

$(TRAMP_HDR): $(TRAMP_ELF) tools/bin2c.py
	@mkdir -p $(GEN_DIR)
	@$(OBJCOPY) -O binary $(TRAMP_ELF) $(TRAMP_BIN)
	@python3 tools/bin2c.py $(TRAMP_BIN) $(TRAMP_ELF) smp_trampoline $@ $(CROSS)nm

$(OBJ_DIR)/arch/x86_64/kernel/smp.o: $(TRAMP_HDR)

$(KERNEL_ELF): $(OBJS) arch/x86_64/boot/linker.ld
	@mkdir -p $(dir $@)
	@$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@echo "  LD      $@"

image: $(IMAGE)

$(IMAGE): $(KERNEL_ELF) $(MODULE_UNSIGNED) $(MODULE_HOLD_UNSIGNED) bootloader_all $(wildcard usr/*.c usr/*.S usr/*.ld usr/lib/*.c usr/lib/*.h usr/mods/*.c) tools/mkimage.py tools/mkcpio.py tools/mkuserblob.py tools/sign_module.py include/freax/version.h
	@python3 tools/mkimage.py

bootloader_all:
	@$(MAKE) -C bootloader CROSS=$(CROSS) NASM=$(NASM)

check:
	@python3 scripts/make_check.py

test: all check
	@bash tests/level_L11.sh
	@bash tests/run_tests.sh
	@python3 tests/time/check_uptime.py --trials 5 --mode mixed
	@bash tests/run_ktest.sh
	@python3 tests/mm/slab_double_free.py
	@python3 tests/security/paging_fault.py
	@python3 tests/security/mmguard.py
	@python3 tests/security/restrict.py
	@python3 tests/security/captest.py
	@python3 tests/security/policy.py
	@python3 tests/security/pidns_lifecycle.py
	@python3 tests/sched/fd_alloc_failure.py
	@python3 tests/native_apps.py

clean:
	@rm -rf $(BUILD_DIR) $(IMAGE) $(GEN_CONFIG) .config
	@$(MAKE) -C bootloader CROSS=$(CROSS) clean

-include $(DEPS)
-include $(MODULE_UNSIGNED:.ko=.d) $(MODULE_HOLD_UNSIGNED:.ko=.d)

test/uptime: image
	@python3 tests/time/check_uptime.py --trials 5 --mode mixed

test-apps: image
	@python3 tests/native_apps.py

art:
	python3 tools/make_freax_art.py
	python3 tools/import_icons.py

.PHONY: all defconfig menuconfig oldconfig image art test test/uptime test-apps clean bootloader_all FORCE_MODULE_KEY
