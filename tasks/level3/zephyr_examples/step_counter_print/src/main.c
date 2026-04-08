/*
 * Step Counter using GY-521 (MPU6050) on Arduino Nano 33 BLE
 * Zephyr RTOS Framework
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>
#include <math.h>

/* MPU6050 I2C Address */
#define MPU6050_ADDR         0x68

/* MPU6050 Registers */
#define MPU6050_WHO_AM_I     0x75
#define MPU6050_PWR_MGMT_1   0x6B
#define MPU6050_ACCEL_CONFIG 0x1C
#define MPU6050_ACCEL_XOUT_H 0x3B
#define MPU6050_GYRO_XOUT_H  0x43

/* I2C Device */
#define I2C_NODE DT_NODELABEL(i2c0)
static const struct device *i2c_dev;

/* Step detection parameters */
#define SAMPLE_PERIOD_MS     50      // 50ms sampling (20 Hz)
#define ACCEL_THRESHOLD      1.2f    // Acceleration threshold in g
#define STEP_TIMEOUT_MS      300     // Minimum time between steps
#define WINDOW_SIZE          5       // Moving average window

/* Timer */
static struct k_timer sample_timer;
static struct k_work sample_work;

/* Step counter state */
static uint32_t step_count = 0;
static int64_t last_step_time = 0;
static float accel_history[WINDOW_SIZE] = {0};
static int history_index = 0;
static bool peak_detected = false;

/* IMU data structure */
typedef struct {
    int16_t accel_x, accel_y, accel_z;
    int16_t gyro_x, gyro_y, gyro_z;
} mpu6050_data_t;

/* I2C write function */
static int i2c_write_reg(uint8_t reg_addr, uint8_t value)
{
    uint8_t buf[2] = {reg_addr, value};
    return i2c_write(i2c_dev, buf, 2, MPU6050_ADDR);
}

/* I2C read function */
static int i2c_read_reg(uint8_t reg_addr, uint8_t *data, size_t len)
{
    int ret;
    
    ret = i2c_write(i2c_dev, &reg_addr, 1, MPU6050_ADDR);
    if (ret < 0) {
        return ret;
    }
    
    return i2c_read(i2c_dev, data, len, MPU6050_ADDR);
}

/* Initialize MPU6050 */
static int mpu6050_init(void)
{
    uint8_t who_am_i;
    int ret;

    /* Check WHO_AM_I register */
    ret = i2c_read_reg(MPU6050_WHO_AM_I, &who_am_i, 1);
    if (ret < 0) {
        printk("Failed to read WHO_AM_I register\n");
        return ret;
    }

    if (who_am_i != 0x68) {
        printk("MPU6050 not found. WHO_AM_I: 0x%02X\n", who_am_i);
        return -ENODEV;
    }

    /* Wake up MPU6050 (clear sleep bit) */
    ret = i2c_write_reg(MPU6050_PWR_MGMT_1, 0x00);
    if (ret < 0) {
        printk("Failed to wake up MPU6050\n");
        return ret;
    }

    k_sleep(K_MSEC(100));

    /* Set accelerometer range to ±2g */
    ret = i2c_write_reg(MPU6050_ACCEL_CONFIG, 0x00);
    if (ret < 0) {
        printk("Failed to configure accelerometer\n");
        return ret;
    }

    printk("MPU6050 initialized successfully\n");
    return 0;
}

/* Read MPU6050 data */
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
    data->gyro_x = (buffer[8] << 8) | buffer[9];
    data->gyro_y = (buffer[10] << 8) | buffer[11];
    data->gyro_z = (buffer[12] << 8) | buffer[13];

    return 0;
}

/* Calculate magnitude of acceleration vector */
static float calculate_accel_magnitude(mpu6050_data_t *data)
{
    /* Convert to g (±2g range, 16384 LSB/g) */
    float accel_x_g = data->accel_x / 16384.0f;
    float accel_y_g = data->accel_y / 16384.0f;
    float accel_z_g = data->accel_z / 16384.0f;

    /* Calculate magnitude */
    float magnitude = sqrtf(accel_x_g * accel_x_g + 
                           accel_y_g * accel_y_g + 
                           accel_z_g * accel_z_g);

    return magnitude;
}

/* Moving average filter */
static float moving_average(float new_value)
{
    accel_history[history_index] = new_value;
    history_index = (history_index + 1) % WINDOW_SIZE;

    float sum = 0.0f;
    for (int i = 0; i < WINDOW_SIZE; i++) {
        sum += accel_history[i];
    }

    return sum / WINDOW_SIZE;
}

/* Step detection algorithm */
static void detect_step(float accel_magnitude)
{
    static float prev_magnitude = 1.0f;
    int64_t current_time = k_uptime_get();

    /* Apply moving average filter */
    float filtered_magnitude = moving_average(accel_magnitude);

    /* Detect peak (acceleration spike) */
    if (filtered_magnitude > ACCEL_THRESHOLD && 
        filtered_magnitude > prev_magnitude && 
        !peak_detected) {
        
        /* Check if enough time has passed since last step */
        if ((current_time - last_step_time) > STEP_TIMEOUT_MS) {
            step_count++;
            last_step_time = current_time;
            peak_detected = true;
            
            printk("Step detected! Total steps: %u\n", step_count);
        }
    }

    /* Reset peak detection when magnitude drops below threshold */
    if (filtered_magnitude < (ACCEL_THRESHOLD * 0.8f)) {
        peak_detected = false;
    }

    prev_magnitude = filtered_magnitude;
}

/* Work handler for sensor reading */
static void sample_work_handler(struct k_work *work)
{
    mpu6050_data_t imu_data;
    int ret;

    /* Read sensor data */
    ret = mpu6050_read_data(&imu_data);
    if (ret < 0) {
        printk("Failed to read MPU6050 data\n");
        return;
    }

    /* Calculate acceleration magnitude */
    float accel_magnitude = calculate_accel_magnitude(&imu_data);

    /* Detect steps */
    detect_step(accel_magnitude);
}

/* Timer callback */
static void sample_timer_handler(struct k_timer *timer)
{
    k_work_submit(&sample_work);
}

int main(void)
{
    int ret;

    printk("\n=== Step Counter - Arduino Nano 33 BLE ===\n");
    printk("Using MPU6050 (GY-521) on I2C0\n\n");

    /* Get I2C device */
    i2c_dev = DEVICE_DT_GET(I2C_NODE);
    if (!device_is_ready(i2c_dev)) {
        printk("I2C device not ready\n");
        return -1;
    }

    printk("I2C device ready\n");

    /* Initialize MPU6050 */
    ret = mpu6050_init();
    if (ret < 0) {
        printk("MPU6050 initialization failed\n");
        return -1;
    }

    /* Initialize work queue */
    k_work_init(&sample_work, sample_work_handler);

    /* Initialize and start timer */
    k_timer_init(&sample_timer, sample_timer_handler, NULL);
    k_timer_start(&sample_timer, K_MSEC(SAMPLE_PERIOD_MS), K_MSEC(SAMPLE_PERIOD_MS));

    printk("Step counter started!\n");
    printk("Walk around to count steps...\n\n");

    /* Main loop - print step count periodically */
    uint32_t last_printed_count = 0;
    while (1) {
        k_sleep(K_MSEC(5000));
        
        if (step_count != last_printed_count) {
            printk("Current step count: %u\n", step_count);
            last_printed_count = step_count;
        }
    }

    return 0;
}