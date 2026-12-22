#ifndef COMMANDLINEH
#define COMMANDLINEH
#define TERM_UART        UART_NUM_0
#define TERM_BAUDRATE    115200
#define TERM_TX_PIN      UART_PIN_NO_CHANGE   
#define TERM_RX_PIN      UART_PIN_NO_CHANGE
#define TERM_BUF_SIZE    1024
#define TERM_LINE_MAX    256
#define PROMPT           "ClawBot> "


void terminal_loop(void);
#endif