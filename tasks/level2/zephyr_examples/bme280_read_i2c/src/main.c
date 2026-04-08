/*
 * Arduino Nano 33 BLE - BME280 Sensor Reader
 * Reads temperature and humidity from BME280 via I2C and prints to console
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>

/* BME280 I2C address (SDO to GND = 0x76, SDO to VDD = 0x77) */
#define BME280_I2C_ADDR         0x77

/* BME280 Register addresses */
#define BME280_REG_CHIP_ID      0xD0
#define BME280_REG_RESET        0xE0
#define BME280_REG_CTRL_HUM     0xF2
#define BME280_REG_STATUS       0xF3
#define BME280_REG_CTRL_MEAS    0xF4
#define BME280_REG_CONFIG       0xF5
#define BME280_REG_PRESS_MSB    0xF7
#define BME280_REG_TEMP_MSB     0xFA
#define BME280_REG_HUM_MSB      0xFD

/* Calibration data registers */
#define BME280_REG_CALIB_00     0x88
#define BME280_REG_CALIB_26     0xE1

/* Expected chip ID */
#define BME280_CHIP_ID          0x60

/* Calibration data structure */
struct bme280_calib_data {
	uint16_t dig_T1;
	int16_t  dig_T2;
	int16_t  dig_T3;
	uint16_t dig_P1;
	int16_t  dig_P2;
	int16_t  dig_P3;
	int16_t  dig_P4;
	int16_t  dig_P5;
	int16_t  dig_P6;
	int16_t  dig_P7;
	int16_t  dig_P8;
	int16_t  dig_P9;
	uint8_t  dig_H1;
	int16_t  dig_H2;
	uint8_t  dig_H3;
	int16_t  dig_H4;
	int16_t  dig_H5;
	int8_t   dig_H6;
};

static struct bme280_calib_data calib;
static int32_t t_fine;





/* Get I2C device */
static const struct device *i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c0));


static void i2c_scan(void)
{
    printk("Scanning I2C bus...\n");
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        uint8_t dummy;
        int ret = i2c_read(i2c_dev, &dummy, 1, addr);
        if (ret == 0) {
            printk("Found device at 0x%02X\n", addr);
        }
    }
    printk("Scan complete\n");
}

/* Write a single register */
static int bme280_write_reg(uint8_t reg, uint8_t value)
{
	uint8_t buf[2] = {reg, value};
	return i2c_write(i2c_dev, buf, 2, BME280_I2C_ADDR);
}

/* Read registers */
static int bme280_read_regs(uint8_t reg, uint8_t *data, uint8_t len)
{
	return i2c_write_read(i2c_dev, BME280_I2C_ADDR, &reg, 1, data, len);
}

/* Read calibration data */
static int bme280_read_calibration(void)
{
	uint8_t calib_data[26];
	uint8_t calib_hum[7];
	int ret;

	/* Read temperature and pressure calibration data (0x88-0xA1) */
	ret = bme280_read_regs(BME280_REG_CALIB_00, calib_data, 26);
	if (ret < 0) {
		printk("Failed to read calibration data: %d\n", ret);
		return ret;
	}

	/* Read humidity calibration data (0xE1-0xE7) */
	ret = bme280_read_regs(BME280_REG_CALIB_26, calib_hum, 7);
	if (ret < 0) {
		printk("Failed to read humidity calibration: %d\n", ret);
		return ret;
	}

	/* Parse calibration data */
	calib.dig_T1 = (calib_data[1] << 8) | calib_data[0];
	calib.dig_T2 = (calib_data[3] << 8) | calib_data[2];
	calib.dig_T3 = (calib_data[5] << 8) | calib_data[4];
	
	calib.dig_P1 = (calib_data[7] << 8) | calib_data[6];
	calib.dig_P2 = (calib_data[9] << 8) | calib_data[8];
	calib.dig_P3 = (calib_data[11] << 8) | calib_data[10];
	calib.dig_P4 = (calib_data[13] << 8) | calib_data[12];
	calib.dig_P5 = (calib_data[15] << 8) | calib_data[14];
	calib.dig_P6 = (calib_data[17] << 8) | calib_data[16];
	calib.dig_P7 = (calib_data[19] << 8) | calib_data[18];
	calib.dig_P8 = (calib_data[21] << 8) | calib_data[20];
	calib.dig_P9 = (calib_data[23] << 8) | calib_data[22];
	
	calib.dig_H1 = calib_data[25];
	calib.dig_H2 = (calib_hum[1] << 8) | calib_hum[0];
	calib.dig_H3 = calib_hum[2];
	calib.dig_H4 = (calib_hum[3] << 4) | (calib_hum[4] & 0x0F);
	calib.dig_H5 = (calib_hum[5] << 4) | (calib_hum[4] >> 4);
	calib.dig_H6 = calib_hum[6];

	return 0;
}

/* Compensate temperature (returns temperature in 0.01 degrees C) */
static int32_t bme280_compensate_temp(int32_t adc_T)
{
	int32_t var1, var2, T;

	var1 = ((((adc_T >> 3) - ((int32_t)calib.dig_T1 << 1))) * 
	        ((int32_t)calib.dig_T2)) >> 11;
	var2 = (((((adc_T >> 4) - ((int32_t)calib.dig_T1)) * 
	          ((adc_T >> 4) - ((int32_t)calib.dig_T1))) >> 12) *
	        ((int32_t)calib.dig_T3)) >> 14;
	
	t_fine = var1 + var2;
	T = (t_fine * 5 + 128) >> 8;
	
	return T;
}

/* Compensate humidity (returns humidity in 0.001 %RH) */
static uint32_t bme280_compensate_humidity(int32_t adc_H)
{
	int32_t v_x1_u32r;

	v_x1_u32r = (t_fine - ((int32_t)76800));
	v_x1_u32r = (((((adc_H << 14) - (((int32_t)calib.dig_H4) << 20) - 
	               (((int32_t)calib.dig_H5) * v_x1_u32r)) + ((int32_t)16384)) >> 15) *
	             (((((((v_x1_u32r * ((int32_t)calib.dig_H6)) >> 10) * 
	                  (((v_x1_u32r * ((int32_t)calib.dig_H3)) >> 11) + 
	                   ((int32_t)32768))) >> 10) + ((int32_t)2097152)) *
	               ((int32_t)calib.dig_H2) + 8192) >> 14));
	
	v_x1_u32r = (v_x1_u32r - (((((v_x1_u32r >> 15) * (v_x1_u32r >> 15)) >> 7) *
	                           ((int32_t)calib.dig_H1)) >> 4));
	
	v_x1_u32r = (v_x1_u32r < 0 ? 0 : v_x1_u32r);
	v_x1_u32r = (v_x1_u32r > 419430400 ? 419430400 : v_x1_u32r);
	
	return (uint32_t)(v_x1_u32r >> 12);
}

/* Initialize BME280 sensor */
static int bme280_init(void)
{
	uint8_t chip_id;
	int ret;


	/* Check if I2C device is ready */
	if (!device_is_ready(i2c_dev)) {
		printk("I2C device not ready\n");
		return -ENODEV;
	}

	/* Read chip ID */
	ret = bme280_read_regs(BME280_REG_CHIP_ID, &chip_id, 1);
	if (ret < 0) {
		printk("Failed to read chip ID: %d\n", ret);
		return ret;
	}

	if (chip_id != BME280_CHIP_ID) {
		printk("Invalid chip ID: 0x%02X (expected 0x%02X)\n", 
		       chip_id, BME280_CHIP_ID);
		return -EINVAL;
	}

	printk("BME280 detected (chip ID: 0x%02X)\n", chip_id);

	/* Soft reset */
	ret = bme280_write_reg(BME280_REG_RESET, 0xB6);
	if (ret < 0) {
		printk("Failed to reset sensor: %d\n", ret);
		return ret;
	}

	k_msleep(10);

	/* Read calibration data */
	ret = bme280_read_calibration();
	if (ret < 0) {
		return ret;
	}

	/* Configure humidity oversampling (x1) */
	ret = bme280_write_reg(BME280_REG_CTRL_HUM, 0x01);
	if (ret < 0) {
		printk("Failed to configure humidity: %d\n", ret);
		return ret;
	}

	/* Configure temperature and pressure oversampling, normal mode */
	/* osrs_t = x1, osrs_p = x1, mode = normal (0x27) */
	ret = bme280_write_reg(BME280_REG_CTRL_MEAS, 0x27);
	if (ret < 0) {
		printk("Failed to configure measurement: %d\n", ret);
		return ret;
	}

	/* Configure standby time and filter */
	/* t_sb = 0.5ms, filter = off (0x00) */
	ret = bme280_write_reg(BME280_REG_CONFIG, 0x00);
	if (ret < 0) {
		printk("Failed to configure sensor: %d\n", ret);
		return ret;
	}

	k_msleep(100);

	printk("BME280 initialized successfully\n");
	return 0;
}

/* Read sensor data */
static int bme280_read_data(int32_t *temperature, uint32_t *humidity)
{
	uint8_t data[8];
	int32_t adc_T, adc_H;
	int ret;


    
	/* Read all sensor data (0xF7-0xFE) */
	ret = bme280_read_regs(BME280_REG_PRESS_MSB, data, 8);
	if (ret < 0) {
		printk("Failed to read sensor data: %d\n", ret);
		return ret;
	}

	/* Extract raw ADC values */
	adc_T = (data[3] << 12) | (data[4] << 4) | (data[5] >> 4);
	adc_H = (data[6] << 8) | data[7];

	/* Compensate temperature */
	*temperature = bme280_compensate_temp(adc_T);

	/* Compensate humidity */
	*humidity = bme280_compensate_humidity(adc_H);

	return 0;
}

int main(void)
{
	int ret;
	int32_t temperature;
	uint32_t humidity;


    i2c_scan();
	printk("Arduino Nano 33 BLE - BME280 Sensor Reader\n");
	printk("==========================================\n\n");

	/* Initialize BME280 */
	ret = bme280_init();
	if (ret < 0) {
		printk("BME280 initialization failed: %d\n", ret);
		return ret;
	}

	/* Main loop - read and print sensor data every 2 seconds */
	while (1) {
		ret = bme280_read_data(&temperature, &humidity);
		if (ret < 0) {
			printk("Failed to read sensor data\n");
		} else {
			/* Convert to human-readable format */
			int32_t temp_int = temperature / 100;
			int32_t temp_frac = temperature % 100;
			uint32_t hum_int = humidity / 1024;
			uint32_t hum_frac = ((humidity % 1024) * 100) / 1024;

			printk("Temperature: %d.%02d °C  |  Humidity: %u.%02u %%RH\n",
			       temp_int, temp_frac, hum_int, hum_frac);
		}

		k_msleep(2000);
	}

	return 0;
}