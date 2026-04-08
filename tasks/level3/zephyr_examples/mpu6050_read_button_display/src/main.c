#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <stdio.h>

/* MPU6050 I2C Configuration */
#define MPU6050_ADDR         0x68
#define MPU6050_WHO_AM_I     0x75
#define MPU6050_PWR_MGMT_1   0x6B
#define MPU6050_ACCEL_XOUT_H 0x3B
#define MPU6050_GYRO_XOUT_H  0x43

/* LCD1602 Configuration */
#define LCD_ROWS 2
#define LCD_COLS 16

/* Debounce time in milliseconds */
#define DEBOUNCE_TIME_MS 50

/* GPIO callback data */
static struct gpio_callback button_cb_data;
static struct k_sem button_sem;

/* Device pointers */
static const struct device *i2c_dev;
static const struct device *gpio_d7;
static const struct device *gpio_d6;
static const struct device *gpio_d5;
static const struct device *gpio_d4;
static const struct device *gpio_rs;
static const struct device *gpio_e;
static const struct device *gpio_button;

/* GPIO pin numbers */
static gpio_pin_t pin_d7;
static gpio_pin_t pin_d6;
static gpio_pin_t pin_d5;
static gpio_pin_t pin_d4;
static gpio_pin_t pin_rs;
static gpio_pin_t pin_e;
static gpio_pin_t pin_button;

/* MPU6050 data structure */
typedef struct {
    int16_t accel_x, accel_y, accel_z;
    int16_t gyro_x, gyro_y, gyro_z;
} mpu6050_data_t;

/* LCD Functions */
static void lcd_enable_pulse(void)
{
    gpio_pin_set(gpio_e, pin_e, 1);
    k_usleep(1);
    gpio_pin_set(gpio_e, pin_e, 0);
    k_usleep(50);
}

static void lcd_write_nibble(uint8_t nibble)
{
    gpio_pin_set(gpio_d7, pin_d7, (nibble >> 3) & 0x01);
    gpio_pin_set(gpio_d6, pin_d6, (nibble >> 2) & 0x01);
    gpio_pin_set(gpio_d5, pin_d5, (nibble >> 1) & 0x01);
    gpio_pin_set(gpio_d4, pin_d4, nibble & 0x01);
    lcd_enable_pulse();
}

static void lcd_write_byte(uint8_t value, uint8_t mode)
{
    gpio_pin_set(gpio_rs, pin_rs, mode);
    lcd_write_nibble(value >> 4);
    lcd_write_nibble(value & 0x0F);
}

static void lcd_command(uint8_t cmd)
{
    lcd_write_byte(cmd, 0);
}

static void lcd_data(uint8_t data)
{
    lcd_write_byte(data, 1);
}

static void lcd_init(void)
{
    k_msleep(50);
    
    /* Initialize in 4-bit mode */
    lcd_write_nibble(0x03);
    k_msleep(5);
    lcd_write_nibble(0x03);
    k_usleep(150);
    lcd_write_nibble(0x03);
    lcd_write_nibble(0x02);
    
    /* Function set: 4-bit, 2 lines, 5x8 dots */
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

/* I2C Functions */
static int i2c_write_reg(uint8_t reg_addr, uint8_t value)
{
    uint8_t buf[2] = {reg_addr, value};
    return i2c_write(i2c_dev, buf, 2, MPU6050_ADDR);
}

static int i2c_read_reg(uint8_t reg_addr, uint8_t *data, size_t len)
{
    int ret;
    
    ret = i2c_write(i2c_dev, &reg_addr, 1, MPU6050_ADDR);
    if (ret != 0) {
        return ret;
    }
    
    return i2c_read(i2c_dev, data, len, MPU6050_ADDR);
}

/* MPU6050 Functions */
static int mpu6050_init(void)
{
    uint8_t who_am_i;
    int ret;
    
    /* Check WHO_AM_I register */
    ret = i2c_read_reg(MPU6050_WHO_AM_I, &who_am_i, 1);
    if (ret != 0) {
        printk("Failed to read WHO_AM_I\n");
        return ret;
    }
    
    if (who_am_i != 0x68) {
        printk("MPU6050 not found. WHO_AM_I: 0x%02X\n", who_am_i);
        return -1;
    }
    
    /* Wake up MPU6050 */
    ret = i2c_write_reg(MPU6050_PWR_MGMT_1, 0x00);
    if (ret != 0) {
        printk("Failed to wake up MPU6050\n");
        return ret;
    }
    
    k_msleep(100);
    
    printk("MPU6050 initialized successfully\n");
    return 0;
}

static int mpu6050_read_data(mpu6050_data_t *data)
{
    uint8_t buffer[14];
    int ret;
    
    /* Read 14 bytes starting from ACCEL_XOUT_H */
    ret = i2c_read_reg(MPU6050_ACCEL_XOUT_H, buffer, 14);
    if (ret != 0) {
        return ret;
    }
    
    /* Parse data (big-endian) */
    data->accel_x = (buffer[0] << 8) | buffer[1];
    data->accel_y = (buffer[2] << 8) | buffer[3];
    data->accel_z = (buffer[4] << 8) | buffer[5];
    data->gyro_x = (buffer[8] << 8) | buffer[9];
    data->gyro_y = (buffer[10] << 8) | buffer[11];
    data->gyro_z = (buffer[12] << 8) | buffer[13];
    
    return 0;
}

/* Button interrupt handler */
static void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    static uint64_t last_interrupt_time = 0;
    uint64_t current_time = k_uptime_get();
    
    /* Software debouncing */
    if (current_time - last_interrupt_time > DEBOUNCE_TIME_MS) {
        last_interrupt_time = current_time;
        k_sem_give(&button_sem);
    }
}

int main(void)
{
    int ret;
    mpu6050_data_t imu_data;
    char line1[17];
    char line2[17];
    
    printk("MPU6050 LCD Interrupt Demo Starting...\n");
    
    /* Initialize semaphore */
    k_sem_init(&button_sem, 0, 1);
    
    /* Get I2C device */
    i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c0));
    if (!device_is_ready(i2c_dev)) {
        printk("I2C device not ready\n");
        return -1;
    }
    
    /* Get GPIO devices for LCD */
    gpio_d7 = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(d_7), gpios));
    gpio_d6 = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(d_6), gpios));
    gpio_d5 = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(d_5), gpios));
    gpio_d4 = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(d_4), gpios));
    gpio_rs = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(rs), gpios));
    gpio_e = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(e), gpios));
    
    pin_d7 = DT_GPIO_PIN(DT_ALIAS(d_7), gpios);
    pin_d6 = DT_GPIO_PIN(DT_ALIAS(d_6), gpios);
    pin_d5 = DT_GPIO_PIN(DT_ALIAS(d_5), gpios);
    pin_d4 = DT_GPIO_PIN(DT_ALIAS(d_4), gpios);
    pin_rs = DT_GPIO_PIN(DT_ALIAS(rs), gpios);
    pin_e = DT_GPIO_PIN(DT_ALIAS(e), gpios);
    
    /* Configure LCD GPIO pins as outputs */
    gpio_pin_configure(gpio_d7, pin_d7, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure(gpio_d6, pin_d6, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure(gpio_d5, pin_d5, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure(gpio_d4, pin_d4, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure(gpio_rs, pin_rs, GPIO_OUTPUT_INACTIVE);
    gpio_pin_configure(gpio_e, pin_e, GPIO_OUTPUT_INACTIVE);
    
    /* Initialize LCD */
    lcd_init();
    lcd_clear();
    
    /* Get button GPIO device */
    gpio_button = DEVICE_DT_GET(DT_GPIO_CTLR(DT_ALIAS(my_button), gpios));
    pin_button = DT_GPIO_PIN(DT_ALIAS(my_button), gpios);
    
    if (!device_is_ready(gpio_button)) {
        printk("Button GPIO device not ready\n");
        return -1;
    }
    
    /* Configure button as input with pull-up and interrupt */
    ret = gpio_pin_configure(gpio_button, pin_button, GPIO_INPUT | GPIO_PULL_UP);
    if (ret != 0) {
        printk("Failed to configure button GPIO\n");
        return ret;
    }
    
    ret = gpio_pin_interrupt_configure(gpio_button, pin_button, GPIO_INT_EDGE_FALLING);
    if (ret != 0) {
        printk("Failed to configure button interrupt\n");
        return ret;
    }
    
    /* Setup button callback */
    gpio_init_callback(&button_cb_data, button_pressed, BIT(pin_button));
    gpio_add_callback(gpio_button, &button_cb_data);
    
    /* Initialize MPU6050 */
    ret = mpu6050_init();
    if (ret != 0) {
        lcd_clear();
        lcd_set_cursor(0, 0);
        lcd_print("MPU6050 Error!");
        return ret;
    }
    
    /* Display initial message */
    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print("Press button to");
    lcd_set_cursor(0, 1);
    lcd_print("read MPU6050");
    
    printk("System ready. Press button to read sensor.\n");
    
    /* Main loop */
    while (1) {
        /* Wait for button press */
        k_sem_take(&button_sem, K_FOREVER);
        
        /* Read MPU6050 data */
        ret = mpu6050_read_data(&imu_data);
        if (ret == 0) {
            /* Convert to g and dps */
            float accel_x_g = imu_data.accel_x / 16384.0f;
            float accel_y_g = imu_data.accel_y / 16384.0f;
            float accel_z_g = imu_data.accel_z / 16384.0f;
            
            float gyro_x_dps = imu_data.gyro_x / 131.0f;
            float gyro_y_dps = imu_data.gyro_y / 131.0f;
            float gyro_z_dps = imu_data.gyro_z / 131.0f;
            
            /* Format strings for LCD */
            snprintf(line1, sizeof(line1), "A:%4.2f%4.2f%4.2fg", 
                     accel_x_g, accel_y_g, accel_z_g);
            snprintf(line2, sizeof(line2), "G:%4.2f%4.2f%4.2f", 
                     gyro_x_dps, gyro_y_dps, gyro_z_dps);
            
            /* Display on LCD */
            lcd_clear();
            lcd_set_cursor(0, 0);
            lcd_print(line1);
            lcd_set_cursor(0, 1);
            lcd_print(line2);
            
            /* Print to console */
            printk("Accel: %.2f %.2f %.2f g | Gyro: %.2f %.2f %.2f dps\n",
                   accel_x_g, accel_y_g, accel_z_g,
                   gyro_x_dps, gyro_y_dps, gyro_z_dps);
        } else {
            lcd_clear();
            lcd_set_cursor(0, 0);
            lcd_print("Read Error!");
            printk("Failed to read MPU6050 data\n");
        }
    }
    
    return 0;
}