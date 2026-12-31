#include <freax/types.h>
#include <freax/printk.h>

int freax_module_init(void)
{
    printk("mod: unreviewed module loaded\n");
    return 0;
}

void freax_module_exit(void)
{
    printk("mod: unreviewed module exit must not run\n");
}
