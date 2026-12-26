#include <unistd.h>
#include "py/mpconfig.h"
#include "mpy.h"

#ifdef ZTA_SIM
#include <errno.h>
#include <poll.h>
#include "../../SW/sim_pc/base/sim_pc.h"

void mp_hal_poll_events(void) {
    // Sample branches cheaply. The PC driver limits actual SDL calls.
    static unsigned char count;
    if (++count == 0) SimPcServiceEvents();
}
#endif

/*
 * Core UART functions to implement for a port
 */

#if MICROPY_MIN_USE_STM32_MCU
typedef struct {
    volatile uint32_t SR;
    volatile uint32_t DR;
} periph_uart_t;
#define USART1 ((periph_uart_t *)0x40011000)
#endif

// Receive single character
int mp_hal_stdin_rx_chr(void) {
#ifdef ZTA_SIM
    // Wake immediately for input, otherwise keep pumping the window while
    // the user is thinking. This works with a tty and with the VS Code pipe.
    struct pollfd input = {STDIN_FILENO, POLLIN, 0};
    for (;;) {
        SimPcServiceEvents();
        int ready = poll(&input, 1, 25);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0) return 4;
        unsigned char byte;
        ssize_t n = read(STDIN_FILENO, &byte, 1);
        if (n == 1) return byte == '\n' ? '\r' : byte;
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return 4; // EOF or a closed terminal acts like Ctrl+D.
    }
#else
    while (MPY_UartReadAvail() == 0) {}
    return MPY_UartRead();
#endif
}

// Send string of given length
mp_uint_t mp_hal_stdout_tx_strn(const char *str, mp_uint_t len) {
int i;
for(i=0;i < len;i++)
{
   while(MPY_UartWriteAvail()==0);
   MPY_UartWrite(str[i]); 
}
return len;
}
