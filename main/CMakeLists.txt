
idf_component_register(
    SRCS "main.c" "commandline.c" "telegramBot.c" "ota.c"
         "./toolkits/common.c" "./toolkits/system.c" "./toolkits/file.c"
         "./toolkits/wifi.c" "./toolkits/settings.c"
         "./toolkits/scheduler.c" "./toolkits/background.c"
         "./driver/periph_init.c"
         "./driver/bus_i2c.c" "./driver/bus_spi.c" "./driver/bus_uart.c"
         "./driver/pwm.c"
         "./driver/gpio/gpio_out.c" "./driver/gpio/gpio_in.c"
         "./driver/motor/motor_servo.c" "./driver/motor/motor_dc.c"
         "./driver/motor/stepper_stepdir.c" "./driver/motor/stepper_4phase.c"
         "./driver/sensor/analog_in.c" "./driver/sensor/sensor_bh1750.c"
         "./driver/sensor/sensor_bme280.c" "./driver/sensor/sensor_hcsr04.c"
         "./driver/display/font6x12.c" "./driver/display/ssd1306.c"
    INCLUDE_DIRS "." "./toolkits"
         "./driver" "./driver/gpio" "./driver/motor"
         "./driver/sensor" "./driver/display"
)
