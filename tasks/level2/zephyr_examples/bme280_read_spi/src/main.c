#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/sys/printk.h>

#define SLEEP_TIME_MS   2000

int main(void)
{
	const struct device *bme280_dev;
	struct sensor_value temp, humidity;
	int ret;

	printk("BME280 SPI Sensor Application\n");
	printk("Board: Arduino Nano 33 BLE\n");

	/* Get the device binding for the BME280 sensor */
	bme280_dev = DEVICE_DT_GET(DT_NODELABEL(my_sensor));

	if (!device_is_ready(bme280_dev)) {
		printk("Error: BME280 device is not ready\n");
		return -1;
	}

	printk("BME280 sensor initialized successfully\n");

	while (1) {
		/* Trigger a sensor sample fetch */
		ret = sensor_sample_fetch(bme280_dev);
		if (ret) {
			printk("Error: Failed to fetch sample (%d)\n", ret);
			k_sleep(K_MSEC(SLEEP_TIME_MS));
			continue;
		}

		/* Get temperature value */
		ret = sensor_channel_get(bme280_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
		if (ret) {
			printk("Error: Failed to get temperature (%d)\n", ret);
		} else {
			printk("Temperature: %d.%06d °C\n", temp.val1, temp.val2);
		}

		/* Get humidity value */
		ret = sensor_channel_get(bme280_dev, SENSOR_CHAN_HUMIDITY, &humidity);
		if (ret) {
			printk("Error: Failed to get humidity (%d)\n", ret);
		} else {
			printk("Humidity: %d.%06d %%RH\n", humidity.val1, humidity.val2);
		}

		printk("---\n");

		/* Wait before next reading */
		k_sleep(K_MSEC(SLEEP_TIME_MS));
	}

	return 0;
}