/*
 * Arduino Nano 33 BLE - DHT11 Temperature/Humidity Sensor with LCD1602 Display
 *
 * Button press triggers DHT11 read and displays results on LCD1602.
 * LCD is re-initialized after each DHT11 read because the DHT11's
 * gpio_pin_configure_dt calls and irq_lock sections can disturb LCD state
 * on the shared nRF52840 GPIO port.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* ─── GPIO specs from devicetree ─── */
static const struct gpio_dt_spec dht11_pin = GPIO_DT_SPEC_GET(DT_ALIAS(data_dht11), gpios);
static const struct gpio_dt_spec lcd_d7    = GPIO_DT_SPEC_GET(DT_ALIAS(d_7), gpios);
static const struct gpio_dt_spec lcd_d6    = GPIO_DT_SPEC_GET(DT_ALIAS(d_6), gpios);
static const struct gpio_dt_spec lcd_d5    = GPIO_DT_SPEC_GET(DT_ALIAS(d_5), gpios);
static const struct gpio_dt_spec lcd_d4    = GPIO_DT_SPEC_GET(DT_ALIAS(d_4), gpios);
static const struct gpio_dt_spec lcd_rs    = GPIO_DT_SPEC_GET(DT_ALIAS(rs), gpios);
static const struct gpio_dt_spec lcd_e     = GPIO_DT_SPEC_GET(DT_ALIAS(e), gpios);
static const struct gpio_dt_spec button    = GPIO_DT_SPEC_GET(DT_ALIAS(my_button), gpios);

/* ─── Button semaphore and callback ─── */
static K_SEM_DEFINE(button_sem, 0, 1);
static struct gpio_callback button_cb_data;

void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	k_sem_give(&button_sem);
}

/* ─── LCD constants ─── */
#define LCD_CLEAR        0x01
#define LCD_HOME         0x02
#define LCD_ENTRY_MODE   0x06
#define LCD_DISPLAY_ON   0x0C
#define LCD_DISPLAY_OFF  0x08
#define LCD_FUNCTION_SET 0x28
#define LCD_SET_DDRAM    0x80

/* ─── DHT11 constants (microseconds) ─── */
#define DHT11_START_LOW_US     18000
#define DHT11_START_HIGH_US    30
#define DHT11_TIMEOUT_US       100
#define DHT11_BIT_THRESHOLD_US 40

/* DHT11 pin control macros */
#define DHT11_LOW()     gpio_pin_configure_dt(&dht11_pin, GPIO_OUTPUT_INACTIVE)
#define DHT11_RELEASE() gpio_pin_configure_dt(&dht11_pin, GPIO_INPUT | GPIO_PULL_UP)
#define DHT11_READ()    gpio_pin_get_dt(&dht11_pin)

/* ═══════════════════════════════════════════
 *  LCD driver — identical to working Hello World
 * ═══════════════════════════════════════════ */

static void lcd_pulse_enable(void)
{
	gpio_pin_set_dt(&lcd_e, 1);
	k_usleep(1);
	gpio_pin_set_dt(&lcd_e, 0);
	k_usleep(50);
}

static void lcd_write_nibble(uint8_t nibble)
{
	gpio_pin_set_dt(&lcd_d7, (nibble >> 3) & 0x01);
	gpio_pin_set_dt(&lcd_d6, (nibble >> 2) & 0x01);
	gpio_pin_set_dt(&lcd_d5, (nibble >> 1) & 0x01);
	gpio_pin_set_dt(&lcd_d4, (nibble >> 0) & 0x01);
	lcd_pulse_enable();
}

static void lcd_write_byte(uint8_t data, bool is_data)
{
	gpio_pin_set_dt(&lcd_rs, is_data ? 1 : 0);
	k_usleep(1);
	lcd_write_nibble((data >> 4) & 0x0F);
	lcd_write_nibble(data & 0x0F);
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

static void lcd_set_cursor(uint8_t row, uint8_t col)
{
	uint8_t address = (row == 0) ? 0x00 : 0x40;
	address += col;
	lcd_command(LCD_SET_DDRAM | address);
}

static void lcd_print(const char *str)
{
	while (*str) {
		lcd_data(*str++);
	}
}

static void lcd_init(void)
{
	gpio_pin_configure_dt(&lcd_d7, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d6, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d5, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d4, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_rs, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_e,  GPIO_OUTPUT_INACTIVE);

	k_msleep(50);

	gpio_pin_set_dt(&lcd_rs, 0);

	lcd_write_nibble(0x03);
	k_msleep(5);
	lcd_write_nibble(0x03);
	k_usleep(150);
	lcd_write_nibble(0x03);
	k_usleep(150);

	lcd_write_nibble(0x02);
	k_usleep(150);

	lcd_command(LCD_FUNCTION_SET);
	lcd_command(LCD_DISPLAY_OFF);
	lcd_command(LCD_CLEAR);
	k_msleep(2);
	lcd_command(LCD_ENTRY_MODE);
	lcd_command(LCD_DISPLAY_ON);
}

/* ═══════════════════════════════════════════
 *  DHT11 driver
 * ═══════════════════════════════════════════ */

static int dht11_wait_level(uint8_t level, uint32_t timeout_us)
{
	uint32_t start = k_cyc_to_us_floor32(k_cycle_get_32());
	while (DHT11_READ() != level) {
		if ((k_cyc_to_us_floor32(k_cycle_get_32()) - start) > timeout_us) {
			return -1;
		}
	}
	return 0;
}

static int dht11_measure_pulse(uint8_t level, uint32_t timeout_us)
{
	uint32_t start = k_cyc_to_us_floor32(k_cycle_get_32());
	while (DHT11_READ() == level) {
		if ((k_cyc_to_us_floor32(k_cycle_get_32()) - start) > timeout_us) {
			return -1;
		}
	}
	return k_cyc_to_us_floor32(k_cycle_get_32()) - start;
}

static int dht11_read_bit(void)
{
	int key = irq_lock();

	if (dht11_wait_level(0, DHT11_TIMEOUT_US) < 0) {
		irq_unlock(key);
		return -1;
	}
	if (dht11_wait_level(1, DHT11_TIMEOUT_US) < 0) {
		irq_unlock(key);
		return -1;
	}

	int duration = dht11_measure_pulse(1, DHT11_TIMEOUT_US);
	irq_unlock(key);

	if (duration < 0) {
		return -1;
	}
	return (duration > DHT11_BIT_THRESHOLD_US) ? 1 : 0;
}

static int dht11_read(uint8_t *data)
{
	int key;

	key = irq_lock();
	DHT11_LOW();
	irq_unlock(key);
	k_busy_wait(DHT11_START_LOW_US);

	key = irq_lock();
	DHT11_RELEASE();
	irq_unlock(key);
	k_busy_wait(DHT11_START_HIGH_US);

	if (dht11_wait_level(0, DHT11_TIMEOUT_US) < 0) {
		printk("DHT11: No response LOW\n");
		return -1;
	}
	if (dht11_wait_level(1, DHT11_TIMEOUT_US) < 0) {
		printk("DHT11: No response HIGH\n");
		return -1;
	}
	if (dht11_wait_level(0, DHT11_TIMEOUT_US) < 0) {
		printk("DHT11: No data start\n");
		return -1;
	}

	for (int i = 0; i < 5; i++) {
		data[i] = 0;
		for (int j = 7; j >= 0; j--) {
			int bit = dht11_read_bit();
			if (bit < 0) {
				printk("DHT11: Bit read error byte %d bit %d\n", i, 7 - j);
				return -1;
			}
			data[i] |= (bit << j);
		}
	}

	uint8_t checksum = data[0] + data[1] + data[2] + data[3];
	if (checksum != data[4]) {
		printk("DHT11: Checksum error (calc: 0x%02X, recv: 0x%02X)\n",
		       checksum, data[4]);
		return -1;
	}

	return 0;
}

/* ═══════════════════════════════════════════
 *  Main
 * ═══════════════════════════════════════════ */

int main(void)
{
	int ret;
	uint8_t dht11_data[5];
	char line[17];

	printk("DHT11 + LCD1602 Application Starting\n");

	/* Check GPIO readiness */
	if (!gpio_is_ready_dt(&dht11_pin)) {
		printk("DHT11 GPIO not ready\n");
		return -1;
	}
	DHT11_RELEASE();

	if (!device_is_ready(lcd_d7.port) || !device_is_ready(lcd_d6.port) ||
	    !device_is_ready(lcd_d5.port) || !device_is_ready(lcd_d4.port) ||
	    !device_is_ready(lcd_rs.port) || !device_is_ready(lcd_e.port)) {
		printk("LCD GPIO not ready\n");
		return -1;
	}

	/* Initialize LCD and show startup message */
	lcd_init();
	lcd_command(LCD_CLEAR);
	k_msleep(2);
	lcd_set_cursor(0, 0);
	lcd_print("Press Button");

	/* Initialize button with interrupt */
	if (!gpio_is_ready_dt(&button)) {
		printk("Button GPIO not ready\n");
		return -1;
	}

	ret = gpio_pin_configure_dt(&button, GPIO_INPUT);
	if (ret < 0) {
		printk("Button configure failed: %d\n", ret);
		return -1;
	}

	ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_TO_ACTIVE);
	if (ret < 0) {
		printk("Button interrupt configure failed: %d\n", ret);
		return -1;
	}

	gpio_init_callback(&button_cb_data, button_pressed, BIT(button.pin));
	gpio_add_callback(button.port, &button_cb_data);

	printk("System ready. Press button to read DHT11.\n");

	while (1) {
		k_sem_take(&button_sem, K_FOREVER);
		printk("Button pressed, reading DHT11...\n");

		/* Read DHT11 — this disturbs GPIO/IRQ state */
		ret = dht11_read(dht11_data);

		/*
		 * Re-initialize the LCD after every DHT11 read.
		 * The DHT11 driver uses gpio_pin_configure_dt (which can
		 * affect shared GPIO port state on nRF52840) and irq_lock
		 * (which disrupts kernel timing). Both can leave the LCD
		 * in an undefined state.
		 */
		lcd_init();

		if (ret < 0) {
			lcd_command(LCD_CLEAR);
			k_msleep(2);
			lcd_set_cursor(0, 0);
			lcd_print("DHT11 Error");
			printk("DHT11 read failed\n");
		} else {
			uint8_t rh_int   = dht11_data[0];
			uint8_t rh_dec   = dht11_data[1];
			uint8_t temp_int = dht11_data[2];
			uint8_t temp_dec = dht11_data[3];

			printk("Temp: %d.%d C, RH: %d.%d %%\n",
			       temp_int, temp_dec, rh_int, rh_dec);

			lcd_command(LCD_CLEAR);
			k_msleep(2);

			snprintk(line, sizeof(line), "Temp: %d.%d C", temp_int, temp_dec);
			lcd_set_cursor(0, 0);
			lcd_print(line);

			snprintk(line, sizeof(line), "RH: %d.%d %%", rh_int, rh_dec);
			lcd_set_cursor(1, 0);
			lcd_print(line);
		}

		/* DHT11 requires minimum 2s between reads */
		k_msleep(2000);
	}

	return 0;
}