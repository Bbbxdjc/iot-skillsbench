#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* DHT11 GPIO configuration from device tree */
static const struct gpio_dt_spec dht11_gpio = GPIO_DT_SPEC_GET(DT_ALIAS(data_dht11), gpios);

/* DHT11 timing constants (microseconds) */
#define DHT11_START_SIGNAL_LOW_US    18000
#define DHT11_START_SIGNAL_HIGH_US   40
#define DHT11_RESPONSE_TIMEOUT_US    100
#define DHT11_BIT_TIMEOUT_US         100
#define DHT11_DATA_BITS              40

/* Function to wait for a specific pin level with timeout */
static int dht11_wait_for_level(const struct gpio_dt_spec *spec, int level, uint32_t timeout_us)
{
    uint32_t start = k_cyc_to_us_floor32(k_cycle_get_32());
    
    while (gpio_pin_get_dt(spec) != level) {
        uint32_t elapsed = k_cyc_to_us_floor32(k_cycle_get_32()) - start;
        if (elapsed > timeout_us) {
            return -ETIMEDOUT;
        }
        k_busy_wait(1);
    }
    
    return 0;
}

/* Read DHT11 sensor data */
static int dht11_read(const struct gpio_dt_spec *spec, uint8_t *humidity, uint8_t *temperature)
{
    uint8_t data[5] = {0};
    int ret;
    
    /* Send start signal */
    gpio_pin_configure_dt(spec, GPIO_OUTPUT);
    gpio_pin_set_dt(spec, 0);
    k_usleep(DHT11_START_SIGNAL_LOW_US);
    
    gpio_pin_set_dt(spec, 1);
    k_busy_wait(DHT11_START_SIGNAL_HIGH_US);
    
    /* Switch to input mode */
    gpio_pin_configure_dt(spec, GPIO_INPUT);
    
    /* Wait for DHT11 response */
    ret = dht11_wait_for_level(spec, 0, DHT11_RESPONSE_TIMEOUT_US);
    if (ret < 0) {
        printk("DHT11: No response (timeout waiting for low)\n");
        return ret;
    }
    
    ret = dht11_wait_for_level(spec, 1, DHT11_RESPONSE_TIMEOUT_US);
    if (ret < 0) {
        printk("DHT11: No response (timeout waiting for high)\n");
        return ret;
    }
    
    ret = dht11_wait_for_level(spec, 0, DHT11_RESPONSE_TIMEOUT_US);
    if (ret < 0) {
        printk("DHT11: Response error\n");
        return ret;
    }
    
    /* Read 40 bits of data */
    for (int i = 0; i < DHT11_DATA_BITS; i++) {
        uint32_t high_time;
        
        /* Wait for bit start (high) */
        ret = dht11_wait_for_level(spec, 1, DHT11_BIT_TIMEOUT_US);
        if (ret < 0) {
            printk("DHT11: Bit read timeout\n");
            return ret;
        }
        
        /* Measure high pulse duration */
        uint32_t start = k_cyc_to_us_floor32(k_cycle_get_32());
        ret = dht11_wait_for_level(spec, 0, DHT11_BIT_TIMEOUT_US);
        if (ret < 0) {
            printk("DHT11: Bit read timeout\n");
            return ret;
        }
        high_time = k_cyc_to_us_floor32(k_cycle_get_32()) - start;
        
        /* Determine bit value (0: ~26-28us, 1: ~70us) */
        data[i / 8] <<= 1;
        if (high_time > 40) {
            data[i / 8] |= 1;
        }
    }
    
    /* Verify checksum */
    uint8_t checksum = data[0] + data[1] + data[2] + data[3];
    if (checksum != data[4]) {
        printk("DHT11: Checksum error (calculated: 0x%02X, received: 0x%02X)\n", 
               checksum, data[4]);
        return -EIO;
    }
    
    /* Extract humidity and temperature */
    *humidity = data[0];
    *temperature = data[2];
    
    return 0;
}

int main(void)
{
    int ret;
    uint8_t humidity, temperature;
    
    printk("DHT11 Sensor Reader - Arduino Nano 33 BLE (Zephyr)\n");
    
    /* Check if GPIO device is ready */
    if (!gpio_is_ready_dt(&dht11_gpio)) {
        printk("Error: DHT11 GPIO device is not ready\n");
        return -ENODEV;
    }
    
    /* Configure GPIO as input initially */
    ret = gpio_pin_configure_dt(&dht11_gpio, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: Failed to configure DHT11 GPIO (%d)\n", ret);
        return ret;
    }
    
    printk("DHT11 sensor initialized successfully\n");
    
    /* Main loop - read sensor every 2 seconds */
    while (1) {
        ret = dht11_read(&dht11_gpio, &humidity, &temperature);
        
        if (ret == 0) {
            printk("Temperature: %d°C, Humidity: %d%%\n", temperature, humidity);
        } else {
            printk("Error: Failed to read DHT11 sensor (error code: %d)\n", ret);
        }
        
        /* DHT11 requires at least 1 second between readings */
        k_sleep(K_MSEC(2000));
    }
    
    return 0;
}