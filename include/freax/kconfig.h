#ifndef FREAX_KCONFIG_H
#define FREAX_KCONFIG_H

#include <autoconf.h>

#ifndef CONFIG_FREAX_X86_64
#define CONFIG_FREAX_X86_64 1
#endif

#ifndef CONFIG_HZ
#define CONFIG_HZ 1000
#endif

#ifndef CONFIG_PRINTK_RING_SIZE
#define CONFIG_PRINTK_RING_SIZE 16384
#endif

#ifndef CONFIG_NR_CPUS
#define CONFIG_NR_CPUS 8
#endif

#endif