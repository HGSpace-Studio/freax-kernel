#include <freax/types.h>
#include <freax/tty.h>
#include <freax/wait.h>
#include <freax/keyboard.h>
#include <asm/serial.h>

struct wait_queue console_input_wait = WAIT_QUEUE_INITIALIZER(console_input_wait);

void console_input_wake(void)
{
    wait_queue_wake_all(&console_input_wait);
}

bool console_input_pending(void)
{
    return keyboard_has_data() || serial_has_data();
}
