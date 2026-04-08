#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* LCD1602 Commands */
#define LCD_CLEAR           0x01
#define LCD_HOME            0x02
#define LCD_ENTRY_MODE      0x06
#define LCD_DISPLAY_ON      0x0C
#define LCD_DISPLAY_OFF     0x08
#define LCD_FUNCTION_SET    0x28  /* 4-bit mode, 2 lines, 5x8 dots */
#define LCD_SET_DDRAM       0x80

/* GPIO aliases from device tree */
static const struct gpio_dt_spec lcd_d7 = GPIO_DT_SPEC_GET(DT_ALIAS(d_7), gpios);
static const struct gpio_dt_spec lcd_d6 = GPIO_DT_SPEC_GET(DT_ALIAS(d_6), gpios);
static const struct gpio_dt_spec lcd_d5 = GPIO_DT_SPEC_GET(DT_ALIAS(d_5), gpios);
static const struct gpio_dt_spec lcd_d4 = GPIO_DT_SPEC_GET(DT_ALIAS(d_4), gpios);
static const struct gpio_dt_spec lcd_rs = GPIO_DT_SPEC_GET(DT_ALIAS(rs), gpios);
static const struct gpio_dt_spec lcd_e  = GPIO_DT_SPEC_GET(DT_ALIAS(e), gpios);

/* Function prototypes */
static void lcd_pulse_enable(void);
static void lcd_write_nibble(uint8_t nibble);
static void lcd_write_byte(uint8_t data, bool is_data);
static void lcd_command(uint8_t cmd);
static void lcd_data(uint8_t data);
static void lcd_init(void);
static void lcd_set_cursor(uint8_t row, uint8_t col);
static void lcd_print(const char *str);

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
	
	/* Send high nibble */
	lcd_write_nibble((data >> 4) & 0x0F);
	
	/* Send low nibble */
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

static void lcd_init(void)
{
	/* Initialize GPIO pins */
	gpio_pin_configure_dt(&lcd_d7, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d6, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d5, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_d4, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_rs, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&lcd_e, GPIO_OUTPUT_INACTIVE);
	
	k_msleep(50);  /* Wait for LCD to power up */
	
	/* Initialize LCD in 4-bit mode */
	gpio_pin_set_dt(&lcd_rs, 0);
	
	/* Send 0x03 three times for initialization */
	lcd_write_nibble(0x03);
	k_msleep(5);
	lcd_write_nibble(0x03);
	k_usleep(150);
	lcd_write_nibble(0x03);
	k_usleep(150);
	
	/* Switch to 4-bit mode */
	lcd_write_nibble(0x02);
	k_usleep(150);
	
	/* Function set: 4-bit, 2 lines, 5x8 font */
	lcd_command(LCD_FUNCTION_SET);
	
	/* Display off */
	lcd_command(LCD_DISPLAY_OFF);
	
	/* Clear display */
	lcd_command(LCD_CLEAR);
	k_msleep(2);
	
	/* Entry mode set */
	lcd_command(LCD_ENTRY_MODE);
	
	/* Display on, cursor off, blink off */
	lcd_command(LCD_DISPLAY_ON);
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

int main(void)
{
	printk("LCD1602 Hello World Demo\n");
	
	/* Check if GPIO devices are ready */
	if (!device_is_ready(lcd_d7.port) || !device_is_ready(lcd_d6.port) ||
	    !device_is_ready(lcd_d5.port) || !device_is_ready(lcd_d4.port) ||
	    !device_is_ready(lcd_rs.port) || !device_is_ready(lcd_e.port)) {
		printk("Error: GPIO device not ready\n");
		return -1;
	}
	
	/* Initialize LCD */
	lcd_init();
	
	/* Clear display */
	lcd_command(LCD_CLEAR);
	k_msleep(2);
	
	/* Display "Hello World" centered on first line
	 * LCD1602 has 16 columns, "Hello World" is 11 characters
	 * Center position: (16 - 11) / 2 = 2.5, use column 2 or 3
	 */
	lcd_set_cursor(0, 3);  /* Row 0, Column 3 for centering */
	lcd_print("Hello World");
	
	printk("Hello World displayed on LCD\n");
	
	while (1) {
		k_sleep(K_SECONDS(1));
	}
	
	return 0;
}