#include <freax/types.h>
#include <freax/printk.h>
#include <freax/sched.h>

#define HOLDMOD_INIT_MS 300

int freax_module_init(void)
{
    printk("mod: holdmod init entered\n");
    sched_sleep_ms(HOLDMOD_INIT_MS);
    printk("mod: holdmod init returned\n");
    return 0;
}

void freax_module_exit(void)
{
    printk("mod: holdmod exit returned\n");
}
