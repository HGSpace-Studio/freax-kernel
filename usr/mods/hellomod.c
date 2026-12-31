#include <freax/types.h>
#include <freax/printk.h>
#include <freax/mm.h>

static const char hello[] = "mod: hello from kernel module\n";
static const char bye[] = "mod: goodbye from kernel module\n";
static int loads;
static volatile char storage[2 * PAGE_SIZE];

int freax_module_init(void)
{
    loads++;
    storage[loads] = (char)loads;
    printk("%s", hello);
    return 0;
}

void freax_module_exit(void)
{
    printk("%s", bye);
}
