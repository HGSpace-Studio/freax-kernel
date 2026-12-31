#include <freax/types.h>
#include <freax/printk.h>
#include <freax/errno.h>

int freax_module_init(void)
{
    printk("mod: failmod init entered\n");
    return -EINVAL;
}

void freax_module_exit(void)
{
    printk("mod: failmod exit must not run\n");
}
