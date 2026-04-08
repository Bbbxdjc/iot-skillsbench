/*
 * Arduino Nano 33 BLE - MPU6050 + LCD1602 Averaging Display
 * Platform: nRF52840 + Zephyr RTOS
 * 
 * Reads MPU6050 accelerometer and gyroscope data every 100ms via timer interrupt,
 * calculates 10-sample average, and displays on LCD1602.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>
#include <stdio.h>

/* MPU6050 I2C Configuration */
#define MPU6050_ADDR         0x68
#define MPU6050_WHO_AM_I     0x75
#define MPU6050_PWR_MGMT_1   0x6B
#define MPU6050_ACCEL_XOUT_H 0x3B
#define MPU6050_GYRO_XOUT_H  0x43
#define MPU6050_ACCEL_CONFIG 0x1C
#define MPU6050_GYRO_CONFIG  0x1B

/* LCD1602 Configuration */
#define LCD_ROWS 2
#define LCD_COLS 16

/* Sampling Configuration */
#define SAMPLE_PERIOD_MS 100
#define NUM_SAMPLES 10

/* I2C Device */
static const struct device *i2c_dev;

/* LCD GPIO Pins */
static const struct gpio_dt_spec lcd_rs = GPIO_DT_SPEC_GET(DT_ALIAS(rs), gpios);
static const struct gpio_dt_spec lcd_e = GPIO_DT_SPEC_GET(DT_ALIAS(e), gpios);
static const struct gpio_dt_spec lcd_d4 = GPIO_DT_SPEC_GET(DT_ALIAS(d_4), gpios);
static const struct gpio_dt_spec lcd_d5 = GPIO_DT_SPEC_GET(DT_ALIAS(d_5), gpios);
static const struct gpio_dt_spec lcd_d6 = GPIO_DT_SPEC_GET(DT_ALIAS(d_6), gpios);
static const struct gpio_dt_spec lcd_d7 = GPIO_DT_SPEC_GET(DT_ALIAS(d_7), gpios);

/* Data Structures */
typedef struct {
    int16_t accel_x, accel_y, accel_z;
    int16_t gyro_x, gyro_y, gyro_z;
} mpu6050_data_t;

typedef struct {
    float accel_x, accel_y, accel_z;
    float gyro_x, gyro_y, gyro_z;
} averaged_data_t;

/* Global Variables */
static mpu6050_data_t samples[NUM_SAMPLES];
static int sample_index = 0;
static struct k_timer sample_timer;
static K_SEM_DEFINE(sample_sem, 0, 1);

/* I2C Helper Functions */
static int i2c_write_reg(uint8_t reg_addr, uint8_t value)
{
    uint8_t buf[2] = {reg_addr, value};
    return i2c_write(i2c_dev, buf, 2, MPU6050_ADDR);
}

static int i2c_read_reg(uint8_t reg_addr, uint8_t *data, size_t len)
{
    return i2c_write_read(i2c_dev, MPU6050_ADDR, &reg_addr, 1, data, len);
}

/* LCD Helper Functions */
static void lcd_pulse_enable(void)
{
    gpio_pin_set_dt(&lcd_e, 1);
    k_usleep(1);
    gpio_pin_set_dt(&lcd_e, 0);
    k_usleep(50);
}

static void lcd_write_nibble(uint8_t nibble)
{
    gpio_pin_set_dt(&lcd_d4, (nibble >> 0) & 0x01);
    gpio_pin_set_dt(&lcd_d5, (nibble >> 1) & 0x01);
    gpio_pin_set_dt(&lcd_d6, (nibble >> 2) & 0x01);
    gpio_pin_set_dt(&lcd_d7, (nibble >> 3) & 0x01);
    lcd_pulse_enable();
}

static void lcd_write_byte(uint8_t value, bool is_data)
{
    gpio_pin_set_dt(&lcd_rs, is_data ? 1 : 0);
    lcd_write_nibble(value >> 4);
    lcd_write_nibble(value & 0x0F);
}

static void lcd_command(uint8_t cmd)
{
    lcd_write_byte(cmd, false);
    k_msleep(2);
}

static void lcd_data(uint8_t data)
{
    lcd_write_byte(data, true);
}

static void lcd_init(void)
{
    /* Configure GPIO pins */
    gpio_pin_configure_dt(&lcd_rs, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&lcd_e, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&lcd_d4, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&lcd_d5, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&lcd_d6, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure_dt(&lcd_d7, GPIO_OUTPUT_INACTIVE);

    k_msleep(50);

    /* Initialize LCD in 4-bit mode */
    lcd_write_nibble(0x03);
    k_msleep(5);
    lcd_write_nibble(0x03);
    k_usleep(150);
    lcd_write_nibble(0x03);
    lcd_write_nibble(0x02);

    /* Function set: 4-bit, 2 lines, 5x8 font */
    lcd_command(0x28);
    /* Display on, cursor off, blink off */
    lcd_command(0x0C);
    /* Clear display */
    lcd_command(0x01);
    k_msleep(2);
    /* Entry mode: increment, no shift */
    lcd_command(0x06);
}

static void lcd_clear(void)
{
    lcd_command(0x01);
    k_msleep(2);
}

static void lcd_set_cursor(uint8_t col, uint8_t row)
{
    uint8_t row_offsets[] = {0x00, 0x40};
    lcd_command(0x80 | (col + row_offsets[row]));
}

static void lcd_print(const char *str)
{
    while (*str) {
        lcd_data(*str++);
    }
}

/* MPU6050 Functions */
static int mpu6050_init(void)
{
    uint8_t who_am_i;
    int ret;

    /* Check WHO_AM_I register */
    ret = i2c_read_reg(MPU6050_WHO_AM_I, &who_am_i, 1);
    if (ret < 0) {
        printk("Failed to read WHO_AM_I\n");
        return ret;
    }

    if (who_am_i != 0x68) {
        printk("MPU6050 not found. WHO_AM_I: 0x%02X\n", who_am_i);
        return -1;
    }

    /* Wake up MPU6050 */
    ret = i2c_write_reg(MPU6050_PWR_MGMT_1, 0x00);
    if (ret < 0) {
        printk("Failed to wake up MPU6050\n");
        return ret;
    }

    k_msleep(100);

    /* Configure accelerometer (±2g) */
    ret = i2c_write_reg(MPU6050_ACCEL_CONFIG, 0x00);
    if (ret < 0) {
        return ret;
    }

    /* Configure gyroscope (±250 deg/s) */
    ret = i2c_write_reg(MPU6050_GYRO_CONFIG, 0x00);
    if (ret < 0) {
        return ret;
    }

    printk("MPU6050 initialized successfully\n");
    return 0;
}

static int mpu6050_read_data(mpu6050_data_t *data)
{
    uint8_t buffer[14];
    int ret;

    /* Read 14 bytes starting from ACCEL_XOUT_H */
    ret = i2c_read_reg(MPU6050_ACCEL_XOUT_H, buffer, 14);
    if (ret < 0) {
        return ret;
    }

    /* Parse data (big-endian) */
    data->accel_x = (buffer[0] << 8) | buffer[1];
    data->accel_y = (buffer[2] << 8) | buffer[3];
    data->accel_z = (buffer[4] << 8) | buffer[5];
    /* Skip temperature (buffer[6], buffer[7]) */
    data->gyro_x = (buffer[8] << 8) | buffer[9];
    data->gyro_y = (buffer[10] << 8) | buffer[11];
    data->gyro_z = (buffer[12] << 8) | buffer[13];

    return 0;
}

/* Timer Callback */
static void sample_timer_handler(struct k_timer *timer_id)
{
    k_sem_give(&sample_sem);
}

/* Calculate Average */
static void calculate_average(averaged_data_t *avg)
{
    int32_t sum_accel_x = 0, sum_accel_y = 0, sum_accel_z = 0;
    int32_t sum_gyro_x = 0, sum_gyro_y = 0, sum_gyro_z = 0;

    for (int i = 0; i < NUM_SAMPLES; i++) {
        sum_accel_x += samples[i].accel_x;
        sum_accel_y += samples[i].accel_y;
        sum_accel_z += samples[i].accel_z;
        sum_gyro_x += samples[i].gyro_x;
        sum_gyro_y += samples[i].gyro_y;
        sum_gyro_z += samples[i].gyro_z;
    }

    /* Convert to g (±2g range: 16384 LSB/g) */
    avg->accel_x = (float)sum_accel_x / NUM_SAMPLES / 16384.0f;
    avg->accel_y = (float)sum_accel_y / NUM_SAMPLES / 16384.0f;
    avg->accel_z = (float)sum_accel_z / NUM_SAMPLES / 16384.0f;

    /* Convert to deg/s (±250 deg/s range: 131 LSB/deg/s) */
    avg->gyro_x = (float)sum_gyro_x / NUM_SAMPLES / 131.0f;
    avg->gyro_y = (float)sum_gyro_y / NUM_SAMPLES / 131.0f;
    avg->gyro_z = (float)sum_gyro_z / NUM_SAMPLES / 131.0f;
}

/* Display on LCD */
static void display_data(averaged_data_t *avg)
{
    char line1[17];
    char line2[17];

    snprintf(line1, sizeof(line1), "A:%4.2f%4.2f%4.2fg", 
             avg->accel_x, avg->accel_y, avg->accel_z);
    snprintf(line2, sizeof(line2), "G:%4.2f%4.2f%4.2fd", 
             avg->gyro_x, avg->gyro_y, avg->gyro_z);

    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print(line1);
    lcd_set_cursor(0, 1);
    lcd_print(line2);
}

/* Main Function */
int main(void)
{
    averaged_data_t avg_data;

    printk("Arduino Nano 33 BLE - MPU6050 + LCD1602 Averaging\n");

    /* Get I2C device */
    i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c0));
    if (!device_is_ready(i2c_dev)) {
        printk("I2C device not ready\n");
        return -1;
    }

    /* Initialize LCD */
    lcd_init();
    lcd_clear();
    lcd_print("Initializing...");

    /* Initialize MPU6050 */
    if (mpu6050_init() < 0) {
        lcd_clear();
        lcd_print("MPU6050 Error!");
        return -1;
    }

    /* Initialize timer */
    k_timer_init(&sample_timer, sample_timer_handler, NULL);
    k_timer_start(&sample_timer, K_MSEC(SAMPLE_PERIOD_MS), K_MSEC(SAMPLE_PERIOD_MS));

    printk("Sampling started at %d ms intervals\n", SAMPLE_PERIOD_MS);

    lcd_clear();
    lcd_print("Sampling...");
    k_msleep(1000);

    while (1) {
        /* Wait for timer trigger */
        k_sem_take(&sample_sem, K_FOREVER);

        /* Read MPU6050 data */
        if (mpu6050_read_data(&samples[sample_index]) == 0) {
            sample_index++;

            /* Calculate and display average after 10 samples */
            if (sample_index >= NUM_SAMPLES) {
                sample_index = 0;

                calculate_average(&avg_data);
                display_data(&avg_data);

                printk("Accel: %.2f %.2f %.2f g | Gyro: %.2f %.2f %.2f dps\n",
                       avg_data.accel_x, avg_data.accel_y, avg_data.accel_z,
                       avg_data.gyro_x, avg_data.gyro_y, avg_data.gyro_z);
            }
        } else {
            printk("Failed to read MPU6050\n");
        }
    }

    return 0;
}