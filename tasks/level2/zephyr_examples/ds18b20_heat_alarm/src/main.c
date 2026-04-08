/*
 * Arduino Nano 33 BLE - DS18B20 Temperature Alert System
 * Zephyr RTOS Implementation
 *
 * Monitors DS18B20 temperature sensor via 1-Wire protocol.
 * When temperature exceeds 30°C, flashes LED and sounds buzzer.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Device tree aliases */
static const struct gpio_dt_spec led        = GPIO_DT_SPEC_GET(DT_ALIAS(my_led), gpios);
static const struct gpio_dt_spec buzzer     = GPIO_DT_SPEC_GET(DT_ALIAS(my_buzzer), gpios);
static const struct gpio_dt_spec ds18b20    = GPIO_DT_SPEC_GET(DT_ALIAS(data_ds18b20), gpios);

/* DS18B20 Commands */
#define DS18B20_CMD_SKIP_ROM        0xCC
#define DS18B20_CMD_CONVERT_T       0x44
#define DS18B20_CMD_READ_SCRATCHPAD 0xBE

/* Temperature threshold */
#define TEMP_THRESHOLD_C 30

/* 1-Wire timing (microseconds) */
#define TIMING_RESET_LOW            480
#define TIMING_PRESENCE_SAMPLE      70
#define TIMING_PRESENCE_REMAIN      410   /* 480 - 70 */
#define TIMING_WRITE_0              60
#define TIMING_WRITE_1              6
#define TIMING_WRITE_SLOT           70
#define TIMING_READ_INIT            3
#define TIMING_READ_SAMPLE          10
#define TIMING_READ_SLOT            70
#define TIMING_RECOVERY             2

/*
 * 1-Wire pin control macros.
 * GPIO_OPEN_DRAIN is not supported on nRF52840 in Zephyr,
 * so we switch direction manually instead.
 * OW_LOW:    configure as output inactive (drives LOW)
 * OW_RELEASE: configure as input with pull-up (line floats HIGH)
 */
#define OW_LOW()     gpio_pin_configure_dt(&ds18b20, GPIO_OUTPUT_INACTIVE)
#define OW_RELEASE() gpio_pin_configure_dt(&ds18b20, GPIO_INPUT | GPIO_PULL_UP)

/* ------------------------------------------------------------------ */
/* 1-Wire primitives                                                    */
/* ------------------------------------------------------------------ */

static bool ds18b20_reset(void)
{
    int key = irq_lock();

    OW_LOW();
    k_busy_wait(TIMING_RESET_LOW);

    OW_RELEASE();
    k_busy_wait(TIMING_PRESENCE_SAMPLE);

    int presence = gpio_pin_get_dt(&ds18b20);

    irq_unlock(key);

    /* Wait for presence pulse to finish */
    k_busy_wait(TIMING_PRESENCE_REMAIN);

    return (presence == 0); /* LOW = device present */
}

static void ds18b20_write_bit(uint8_t bit)
{
    int key = irq_lock();

    if (bit & 1) {
        /* Write 1: short LOW pulse then release */
        OW_LOW();
        k_busy_wait(TIMING_WRITE_1);
        OW_RELEASE();
        k_busy_wait(TIMING_WRITE_SLOT - TIMING_WRITE_1);
    } else {
        /* Write 0: hold LOW for full slot */
        OW_LOW();
        k_busy_wait(TIMING_WRITE_0);
        OW_RELEASE();
        k_busy_wait(TIMING_WRITE_SLOT - TIMING_WRITE_0);
    }

    irq_unlock(key);
    k_busy_wait(TIMING_RECOVERY);
}

static uint8_t ds18b20_read_bit(void)
{
    uint8_t bit;
    int key = irq_lock();

    /* Initiate read slot */
    OW_LOW();
    k_busy_wait(TIMING_READ_INIT);

    /* Release and sample within 15µs window */
    OW_RELEASE();
    k_busy_wait(TIMING_READ_SAMPLE);

    bit = gpio_pin_get_dt(&ds18b20);

    irq_unlock(key);

    /* Complete the time slot */
    k_busy_wait(TIMING_READ_SLOT - TIMING_READ_INIT - TIMING_READ_SAMPLE);
    k_busy_wait(TIMING_RECOVERY);

    return bit;
}

static void ds18b20_write_byte(uint8_t byte)
{
    for (int i = 0; i < 8; i++) {
        ds18b20_write_bit(byte & 0x01);
        byte >>= 1;
    }
}

static uint8_t ds18b20_read_byte(void)
{
    uint8_t byte = 0;
    for (int i = 0; i < 8; i++) {
        byte >>= 1;
        if (ds18b20_read_bit()) {
            byte |= 0x80;
        }
    }
    return byte;
}

/* ------------------------------------------------------------------ */
/* DS18B20 higher-level functions                                       */
/* ------------------------------------------------------------------ */

static int ds18b20_init(void)
{
    if (!gpio_is_ready_dt(&ds18b20)) {
        printk("DS18B20 GPIO device not ready\n");
        return -ENODEV;
    }

    /* Idle state: input with pull-up holds line HIGH */
    int ret = gpio_pin_configure_dt(&ds18b20, GPIO_INPUT | GPIO_PULL_UP);
    if (ret < 0) {
        printk("Failed to configure DS18B20 pin: %d\n", ret);
        return ret;
    }

    k_msleep(10);
    return 0;
}

static bool ds18b20_read_temperature(float *temp)
{
    uint8_t scratchpad[9];

    /* --- Start conversion --- */
    if (!ds18b20_reset()) {
        printk("DS18B20 not detected (convert)\n");
        return false;
    }

    ds18b20_write_byte(DS18B20_CMD_SKIP_ROM);
    ds18b20_write_byte(DS18B20_CMD_CONVERT_T);

    /* Wait for 12-bit conversion (750ms max) */
    k_msleep(750);

    /* --- Read scratchpad --- */
    if (!ds18b20_reset()) {
        printk("DS18B20 not detected (read)\n");
        return false;
    }

    ds18b20_write_byte(DS18B20_CMD_SKIP_ROM);
    ds18b20_write_byte(DS18B20_CMD_READ_SCRATCHPAD);

    for (int i = 0; i < 9; i++) {
        scratchpad[i] = ds18b20_read_byte();
    }

    /* Bytes 0-1: temperature LSB/MSB */
    int16_t raw = (scratchpad[1] << 8) | scratchpad[0];

    /* 12-bit resolution: 1 LSB = 0.0625°C */
    *temp = (float)raw * 0.0625f;

    return true;
}

/* ------------------------------------------------------------------ */
/* Alert                                                                */
/* ------------------------------------------------------------------ */

static void alert_sequence(void)
{
    for (int i = 0; i < 5; i++) {
        gpio_pin_set_dt(&led, 1);
        gpio_pin_set_dt(&buzzer, 1);
        k_msleep(200);
        gpio_pin_set_dt(&led, 0);
        gpio_pin_set_dt(&buzzer, 0);
        k_msleep(200);
    }
}

/* ------------------------------------------------------------------ */
/* Main                                                                 */
/* ------------------------------------------------------------------ */

int main(void)
{
    int ret;
    float temperature;

    printk("Arduino Nano 33 BLE - DS18B20 Temperature Alert\n");

    /* LED */
    if (!gpio_is_ready_dt(&led)) {
        printk("LED GPIO not ready\n");
        return -ENODEV;
    }
    ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) { return ret; }

    /* Buzzer */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Buzzer GPIO not ready\n");
        return -ENODEV;
    }
    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) { return ret; }

    /* DS18B20 */
    ret = ds18b20_init();
    if (ret < 0) {
        printk("Failed to initialize DS18B20\n");
        return ret;
    }

    /* Sanity check — confirm sensor is present before looping */
    if (!ds18b20_reset()) {
        printk("ERROR: DS18B20 not found. Check wiring and pull-up resistor.\n");
        return -ENODEV;
    }
    printk("DS18B20 detected OK\n");
    printk("Alert threshold: %d°C\n\n", TEMP_THRESHOLD_C);

    while (1) {
        if (ds18b20_read_temperature(&temperature)) {
            printk("Temperature: %.2f°C\n", (double)temperature);

            if (temperature > TEMP_THRESHOLD_C) {
                printk("ALERT! Temperature exceeds threshold!\n");
                alert_sequence();
            }
        } else {
            printk("Failed to read temperature\n");
        }

        k_msleep(2000);
    }

    return 0;
}