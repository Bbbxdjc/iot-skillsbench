#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>

/* MPU6050 I2C Address */
#define MPU6050_ADDR         0x68

/* MPU6050 Register Addresses */
#define MPU6050_WHO_AM_I     0x75
#define MPU6050_PWR_MGMT_1   0x6B
#define MPU6050_ACCEL_XOUT_H 0x3B
#define MPU6050_GYRO_XOUT_H  0x43
#define MPU6050_SMPLRT_DIV   0x19
#define MPU6050_CONFIG       0x1A
#define MPU6050_GYRO_CONFIG  0x1B
#define MPU6050_ACCEL_CONFIG 0x1C

/* I2C Device */
#define I2C_DEV_NODE DT_NODELABEL(i2c0)

typedef struct {
    int16_t accel_x;
    int16_t accel_y;
    int16_t accel_z;
    int16_t temperature;
    int16_t gyro_x;
    int16_t gyro_y;
    int16_t gyro_z;
} mpu6050_data_t;

static const struct device *i2c_dev;

/* Write a single byte to MPU6050 register */
static int mpu6050_write_reg(uint8_t reg_addr, uint8_t value)
{
    uint8_t buf[2] = {reg_addr, value};
    return i2c_write(i2c_dev, buf, sizeof(buf), MPU6050_ADDR);
}

/* Read multiple bytes from MPU6050 register */
static int mpu6050_read_regs(uint8_t reg_addr, uint8_t *data, uint8_t len)
{
    int ret;
    
    ret = i2c_write(i2c_dev, &reg_addr, 1, MPU6050_ADDR);
    if (ret < 0) {
        return ret;
    }
    
    return i2c_read(i2c_dev, data, len, MPU6050_ADDR);
}

/* Initialize MPU6050 sensor */
static int mpu6050_init(void)
{
    int ret;
    uint8_t who_am_i;
    
    /* Check WHO_AM_I register */
    ret = mpu6050_read_regs(MPU6050_WHO_AM_I, &who_am_i, 1);
    if (ret < 0) {
        printk("Failed to read WHO_AM_I register: %d\n", ret);
        return ret;
    }
    
    if (who_am_i != 0x68) {
        printk("MPU6050 not found. WHO_AM_I: 0x%02X (expected 0x68)\n", who_am_i);
        return -ENODEV;
    }
    
    printk("MPU6050 detected. WHO_AM_I: 0x%02X\n", who_am_i);
    
    /* Wake up MPU6050 (clear sleep bit) */
    ret = mpu6050_write_reg(MPU6050_PWR_MGMT_1, 0x00);
    if (ret < 0) {
        printk("Failed to wake up MPU6050: %d\n", ret);
        return ret;
    }
    
    k_sleep(K_MSEC(100));
    
    /* Set sample rate divider (1kHz / (1 + 7) = 125Hz) */
    ret = mpu6050_write_reg(MPU6050_SMPLRT_DIV, 0x07);
    if (ret < 0) {
        printk("Failed to set sample rate: %d\n", ret);
        return ret;
    }
    
    /* Configure DLPF (Digital Low Pass Filter) */
    ret = mpu6050_write_reg(MPU6050_CONFIG, 0x00);
    if (ret < 0) {
        printk("Failed to configure DLPF: %d\n", ret);
        return ret;
    }
    
    /* Set gyroscope full scale range to ±250°/s */
    ret = mpu6050_write_reg(MPU6050_GYRO_CONFIG, 0x00);
    if (ret < 0) {
        printk("Failed to configure gyroscope: %d\n", ret);
        return ret;
    }
    
    /* Set accelerometer full scale range to ±2g */
    ret = mpu6050_write_reg(MPU6050_ACCEL_CONFIG, 0x00);
    if (ret < 0) {
        printk("Failed to configure accelerometer: %d\n", ret);
        return ret;
    }
    
    printk("MPU6050 initialized successfully\n");
    return 0;
}

/* Read raw sensor data from MPU6050 */
static int mpu6050_read_data(mpu6050_data_t *data)
{
    uint8_t buffer[14];
    int ret;
    
    /* Read 14 bytes starting from ACCEL_XOUT_H */
    ret = mpu6050_read_regs(MPU6050_ACCEL_XOUT_H, buffer, 14);
    if (ret < 0) {
        return ret;
    }
    
    /* Parse data (big-endian format) */
    data->accel_x = (int16_t)((buffer[0] << 8) | buffer[1]);
    data->accel_y = (int16_t)((buffer[2] << 8) | buffer[3]);
    data->accel_z = (int16_t)((buffer[4] << 8) | buffer[5]);
    data->temperature = (int16_t)((buffer[6] << 8) | buffer[7]);
    data->gyro_x = (int16_t)((buffer[8] << 8) | buffer[9]);
    data->gyro_y = (int16_t)((buffer[10] << 8) | buffer[11]);
    data->gyro_z = (int16_t)((buffer[12] << 8) | buffer[13]);
    
    return 0;
}

int main(void)
{
    int ret;
    mpu6050_data_t imu_data;
    
    printk("MPU6050 Reader - Arduino Nano 33 BLE\n");
    printk("=====================================\n\n");
    
    /* Get I2C device */
    i2c_dev = DEVICE_DT_GET(I2C_DEV_NODE);
    if (!device_is_ready(i2c_dev)) {
        printk("I2C device not ready\n");
        return -ENODEV;
    }
    
    printk("I2C device ready\n");
    
    /* Initialize MPU6050 */
    ret = mpu6050_init();
    if (ret < 0) {
        printk("MPU6050 initialization failed: %d\n", ret);
        return ret;
    }
    
    printk("\nStarting sensor readings...\n");
    printk("Format: Accel(X,Y,Z) | Gyro(X,Y,Z) | Temp\n\n");
    
    /* Main loop - read and print sensor data */
    while (1) {
        ret = mpu6050_read_data(&imu_data);
        if (ret < 0) {
            printk("Failed to read sensor data: %d\n", ret);
        } else {
            /* Convert raw values to physical units */
            float accel_x_g = imu_data.accel_x / 16384.0f;
            float accel_y_g = imu_data.accel_y / 16384.0f;
            float accel_z_g = imu_data.accel_z / 16384.0f;
            
            float gyro_x_dps = imu_data.gyro_x / 131.0f;
            float gyro_y_dps = imu_data.gyro_y / 131.0f;
            float gyro_z_dps = imu_data.gyro_z / 131.0f;
            
            float temp_c = (imu_data.temperature / 340.0f) + 36.53f;
            
            /* Print raw values */
            printk("RAW - Accel: %6d %6d %6d | Gyro: %6d %6d %6d | Temp: %6d\n",
                   imu_data.accel_x, imu_data.accel_y, imu_data.accel_z,
                   imu_data.gyro_x, imu_data.gyro_y, imu_data.gyro_z,
                   imu_data.temperature);
            
            /* Print converted values */
            printk("CONV - Accel: %6.2f %6.2f %6.2f g | Gyro: %7.2f %7.2f %7.2f °/s | Temp: %5.2f °C\n\n",
                   accel_x_g, accel_y_g, accel_z_g,
                   gyro_x_dps, gyro_y_dps, gyro_z_dps,
                   temp_c);
        }
        
        /* Read every 100ms (10Hz) */
        k_sleep(K_MSEC(100));
    }
    
    return 0;
}