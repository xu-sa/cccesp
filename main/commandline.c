#include "commandline.h"
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_err.h"
#include "esp_ota_ops.h"
#include "driver/uart.h"
#include "ota.h"

#include <sawifi.h>
#include "telegramBot.h"

typedef struct {
    const char *name;
    const char *desc;
    void (*handler)(int argc, char **argv);
} cmd_t;

//print tools

static void term_write(const char *s)
{
    uart_write_bytes(TERM_UART, s, strlen(s));
}

static void term_printf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    uart_write_bytes(TERM_UART, buf, (n > 0 && n < sizeof(buf)) ? n : sizeof(buf) - 1);
}

//commands 
static void cmd_ota(int argc, char **argv)
{
    if (argc < 2) {
        term_write("Usage: ota <https-firmware-url>\r\n");
        return;
    }
    esp_err_t e = ota_start_url(argv[1]);
    if (e == ESP_OK)
        term_printf("OTA started in background: %s\r\n", argv[1]);
    else if (e == ESP_ERR_INVALID_ARG)
        term_write("Invalid URL: use https:// (or enable CONFIG_CLAWBOT_OTA_ALLOW_HTTP for http://)\r\n");
    else
        term_printf("OTA start failed: %s\r\n", esp_err_to_name(e));
}

static void cmd_ota_switch(int argc, char **argv)
{
    (void)argc; (void)argv;
    esp_err_t e = ota_switch_boot_partition();
    if (e == ESP_OK) {
        const esp_partition_t *p = esp_ota_get_boot_partition();
        term_printf("Next boot partition: %s (reboot to apply)\r\n",
                    p ? p->label : "(unknown)");
    } else {
        term_printf("Switch boot partition failed: %s\r\n", esp_err_to_name(e));
    }
}

static void cmd_help(int argc, char **argv)
{
    (void)argc; (void)argv;
    term_write(
        "Commands:\r\n"
        "  help                                show this help\r\n"
        "  echo <text>                         echo text\r\n"
        "  info                                chip/system info\r\n"
        "  uptime                              uptime in ms\r\n"
        "  heap                                free heap\r\n"
        "  clear                               clear screen\r\n"
        "  reboot                              reboot\r\n"
        "  wifi ap | sta [<ssid> <pass>] | off WiFi mode\r\n"
        "  bot start | stop                    manage Telegram bot\r\n"
        "  bot token [<token>]                 show/set Telegram Bot Token (NVS)\r\n"
        "  bot password [<pass>]               show/set registration password (NVS)\r\n"
        "  ota <https-firmware-url>            OTA upgrade over WiFi\r\n"
        "  ota_switch                          set next boot to the other OTA firmware\r\n");
}

static void cmd_echo(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        term_write(argv[i]);
        if (i != argc - 1) term_write(" ");
    }
    term_write("\r\n");
}

static void cmd_info(int argc, char **argv)
{
    (void)argc; (void)argv;
    esp_chip_info_t info;
    esp_chip_info(&info);
    term_printf(
        "IDF version : %s\r\n"
        "Chip        : %s, cores %d, features 0x%x\r\n"
        "Flash       : %s\r\n",
        esp_get_idf_version(),
        CONFIG_IDF_TARGET, info.cores, info.features,
        (info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");
}

static void cmd_uptime(int argc, char **argv)
{
    (void)argc; (void)argv;
    term_printf("uptime: %lld ms\r\n", esp_timer_get_time() / 1000);
}

static void cmd_heap(int argc, char **argv)
{
    (void)argc; (void)argv;
    term_printf("free heap: %u bytes\r\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
}

static void cmd_clear(int argc, char **argv)
{
    (void)argc; (void)argv;
    term_write("\033[2J\033[H");   /* ANSI clear screen, cursor home */
}

static void cmd_reboot(int argc, char **argv)
{
    (void)argc; (void)argv;
    term_write("restarting...\r\n");
    uart_wait_tx_done(TERM_UART, pdMS_TO_TICKS(200));
    esp_restart();
}

static void cmd_wifi(int argc,char **argv)
{  
    if(argc<=1){
        term_write("Missing parameter. Usage: wifi ap | sta [<ssid> <pass>] | off\r\n");
        return;
    }
    if(!strcmp(argv[1],"ap")){
        wifi_ap_mode();
        term_write("AP mode started\r\n");
    }else
    if(!strcmp(argv[1],"sta")){
        if(argc==2){
            wifi_sta_auto();
            term_write("STA using saved NVS config\r\n");
        }else if(argc<=3){
            term_write("Missing parameter. Usage: wifi sta [<ssid> <pass>]\r\n");
            return;
        }else{
            wifi_sta_mode((const char*)argv[2],(const char*)argv[3]);
            term_printf("STA connecting to AP: %s\r\n",argv[2]);
        }
    }else
    if(!strcmp(argv[1],"off")){
        wifi_shut_down();
        term_write("WiFi turned off\r\n");
    }
    else term_write("Unknown option. Usage: wifi ap | sta [<ssid> <pass>] | off\r\n");
}

static void cmd_bot(int argc,char **argv)
{
    if(argc<=1){
        term_write(
            "Usage:\r\n"
            "  bot start | stop\r\n"
            "  bot token [<token>]     show/set Telegram Bot Token (saved in NVS)\r\n"
            "  bot password [<pass>]   show/set registration password (saved in NVS)\r\n");
        return;
    }
    if(!strcmp(argv[1],"start")){
        if(telegrambot_start())term_write("Bot started\r\n");
        else term_write("Failed to start bot (already running?)\r\n");
    }else
    if(!strcmp(argv[1],"stop")){
        telegrambot_stop();
        term_write("Bot stopping...\r\n");
    }else
    if(!strcmp(argv[1],"token")){
        if(argc>=3){
            esp_err_t e = telegrambot_set_token(argv[2]);
            if(e==ESP_OK) term_write("Telegram token saved to NVS\r\n");
            else term_printf("Failed to save token: %s\r\n",esp_err_to_name(e));
        }else{
            char tok[128];
            telegrambot_copy_token(tok,sizeof(tok));
            term_printf("Telegram token: %s\r\n",tok[0]?tok:"(not set)");
        }
    }else
    if(!strcmp(argv[1],"password")||!strcmp(argv[1],"pass")){
        if(argc>=3){
            esp_err_t e = telegrambot_set_password(argv[2]);
            if(e==ESP_OK) term_write("Registration password saved to NVS\r\n");
            else term_printf("Failed to save password: %s\r\n",esp_err_to_name(e));
        }else{
            char pass[64];
            telegrambot_copy_password(pass,sizeof(pass));
            term_printf("Registration password: %s\r\n",pass[0]?pass:"(not set)");
        }
    }else
    term_write("Unknown option. Usage: bot start | stop | token [<token>] | password [<pass>]\r\n");
}

static const cmd_t g_cmds[] = {
    {"help","display help",cmd_help},
    {"echo","echo text",cmd_echo},
    {"info","system info",cmd_info},
    {"uptime","uptime",cmd_uptime},
    {"heap","free heap",cmd_heap},
    {"clear","clear screen",cmd_clear},
    {"reboot","reboot",cmd_reboot},
    {"wifi","ap | sta [<ssid> <pass>] | off",cmd_wifi},
    {"bot","manage telegram bot: start/stop",cmd_bot},
    {"ota", "ota <https-url>", cmd_ota},
    {"ota_switch", "set next boot to the other OTA firmware", cmd_ota_switch},
    {"","",NULL}
};

static int run_command(char *line)
{
    /* split by whitespace, up to 8 arguments */
    char *argv[8];
    int argc = 0;
    char *tok = strtok(line, " \t");
    while (tok && argc < 8) {
        argv[argc++] = tok;
        tok = strtok(NULL, " \t");
    }
    if (argc == 0) return 0;                    /* empty line */

    for (size_t i = 0; i < sizeof(g_cmds) / sizeof(g_cmds[0]); i++) {
        if (strcmp(argv[0], g_cmds[i].name) == 0) {
            g_cmds[i].handler(argc, argv);
            return 0;
        }
    }
    term_printf("unknown command: %s \r\n", argv[0]);
    return 0;
}

void terminal_loop(void)
{
    char line[TERM_LINE_MAX];
    int  len = 0;

    term_write("\r\n== ESP32-S3 Comm Terminal ==\r\n");
    term_write(PROMPT);

    for (;;) {
        uint8_t ch;
        int n = uart_read_bytes(TERM_UART, &ch, 1, pdMS_TO_TICKS(50));
        if (n <= 0) continue;

        if (ch == '\r' || ch == '\n') {                  /* enter: run command */
            term_write("\r\n");
            if (len > 0) {
                line[len] = '\0';
                run_command(line);
                len = 0;
            }
            term_write(PROMPT);
        }
        else if (ch == 0x08 || ch == 0x7F) {             /* backspace */
            if (len > 0) {
                len--;
                term_write("\b \b");
            }
        }
        else if (ch == 0x03) {                           /* Ctrl+C: clear line */
            term_write("^C\r\n");
            len = 0;
            term_write(PROMPT);
        }
        else if (ch >= 0x20 && ch < 0x7F) {              /* printable char */
            if (len < TERM_LINE_MAX - 1) {
                line[len++] = ch;
                uart_write_bytes(TERM_UART, &ch, 1);
            }
        }
    }
}
