/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/drivers/uart.c
 * Description: PL011 UART driver implementation (polling mode)
 * ============================================================================ */

#include <aeos/uart.h>
#include <aeos/scheduler.h>
#include <aeos/types.h>

/* Helper macros for MMIO register access */
#define MMIO_READ(addr)       (*(volatile uint32_t *)(addr))
#define MMIO_WRITE(addr, val) (*(volatile uint32_t *)(addr) = (val))

/* UART register access macros */
#define UART_REG(offset) (UART0_BASE + (offset))

/**
 * Initialize the UART hardware
 *
 * For QEMU virt board, the UART is already initialized by the firmware,
 * but we configure it explicitly for educational purposes.
 *
 * Baud rate: 115200
 * Data bits: 8
 * Parity: None
 * Stop bits: 1
 */
void uart_init(void)
{
    /* Disable UART while we configure it */
    MMIO_WRITE(UART_REG(UART_CR), 0);

    /* Clear all interrupt masks */
    MMIO_WRITE(UART_REG(UART_IMSC), 0);

    /* Clear any pending interrupts */
    MMIO_WRITE(UART_REG(UART_ICR), 0x7FF);

    /*
     * Set baud rate to 115200
     *
     * For QEMU virt board, UART clock is 24 MHz
     * Baud rate divisor = UART_CLK / (16 * baud_rate)
     *                   = 24000000 / (16 * 115200)
     *                   = 13.020833...
     * Integer part (IBRD) = 13
     * Fractional part (FBRD) = int(0.020833 * 64 + 0.5) = 1
     */
    MMIO_WRITE(UART_REG(UART_IBRD), 13);
    MMIO_WRITE(UART_REG(UART_FBRD), 1);

    /*
     * Set line control register:
     * - 8 data bits
     * - No parity
     * - 1 stop bit
     * - FIFOs enabled
     */
    MMIO_WRITE(UART_REG(UART_LCRH), UART_LCRH_WLEN_8BIT | UART_LCRH_FEN);

    /*
     * Enable UART, transmit, and receive
     */
    MMIO_WRITE(UART_REG(UART_CR),
               UART_CR_UARTEN | UART_CR_TXE | UART_CR_RXE);
}

/**
 * Send a single character to the UART
 * Waits until the transmit FIFO has space
 */
void uart_putc(char c)
{
    /* Wait until transmit FIFO is not full */
    while (MMIO_READ(UART_REG(UART_FR)) & UART_FR_TXFF) {
        /* Busy wait */
    }

    /* Write character to data register */
    MMIO_WRITE(UART_REG(UART_DR), (uint32_t)c);

    /* If newline, also send carriage return for proper terminal display */
    if (c == '\n') {
        uart_putc('\r');
    }
}

/* What has been typed and not read yet. The hardware holds 16 characters, which
 * is not enough for a line pasted while a program runs. */
static char rx_buf[256];
static uint32_t rx_head;
static uint32_t rx_count;

static void rx_fill(void)
{
    while (rx_count < sizeof(rx_buf) &&
           (MMIO_READ(UART_REG(UART_FR)) & UART_FR_RXFE) == 0) {
        rx_buf[(rx_head + rx_count) % sizeof(rx_buf)] = (char)MMIO_READ(UART_REG(UART_DR));
        rx_count++;
    }
}

static char rx_take(void)
{
    char c = rx_buf[rx_head];
    rx_head = (rx_head + 1) % sizeof(rx_buf);
    rx_count--;
    return c;
}

bool uart_data_available(void)
{
    rx_fill();
    return rx_count > 0;
}

char uart_getc(void)
{
    while (!uart_data_available()) {
        sleep_ms(10);
    }
    return rx_take();
}

int uart_read_key(void)
{
    char c = uart_getc();
    if (c != '\x1b') {
        return c;
    }

    /* An arrow is Escape, [ and a letter, and they arrive together. The Escape
     * key comes alone, or before some other key. */
    sleep_ms(20);
    if (!uart_data_available() || rx_buf[rx_head] != '[') {
        return c;
    }
    rx_take();
    char code = uart_data_available() ? rx_take() : 0;
    if (code >= '0' && code <= '9' && uart_data_available()) {
        rx_take();      /* the ~ */
    }
    switch (code) {
        case 'A': return UART_KEY_UP;
        case 'B': return UART_KEY_DOWN;
        case 'C': return UART_KEY_RIGHT;
        case 'D': return UART_KEY_LEFT;
        case '1':
        case 'H': return UART_KEY_HOME;
        case '4':
        case 'F': return UART_KEY_END;
        case '3': return UART_KEY_DELETE;
        case '5': return UART_KEY_PAGE_UP;
        case '6': return UART_KEY_PAGE_DOWN;
        default:  return c;
    }
}

bool uart_take_ctrl_c(void)
{
    rx_fill();
    for (uint32_t i = 0; i < rx_count; i++) {
        if (rx_buf[(rx_head + i) % sizeof(rx_buf)] == CTRL_C) {
            while (rx_take() != CTRL_C) {
            }
            return true;
        }
    }
    return false;
}

/* ============================================================================
 * End of uart.c
 * ============================================================================ */
