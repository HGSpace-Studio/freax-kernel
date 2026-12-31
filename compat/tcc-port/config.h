#ifndef TCC_PORT_CONFIG_H
#define TCC_PORT_CONFIG_H
#define TCC_VERSION "0.9.27"
#define TCC_TARGET_X86_64 1
#define CONFIG_TCC_STATIC 1
#define CONFIG_TCCDIR "/usr/lib/tcc"
#define CONFIG_TCC_CRTPREFIX "/usr/lib"
#define CONFIG_TCC_ELFINTERP "/lib/ld.so"
#define CONFIG_LDDIR "lib"
#define CONFIG_SYSROOT ""
#define CONFIG_TRIPLET "x86_64-fx"
#define CONFIG_TCC_ASM 1
#define CONFIG_TCC_PREDEFS 1
#define CONFIG_TCC_CROSSPREFIX "x86_64-fx-"
#endif
