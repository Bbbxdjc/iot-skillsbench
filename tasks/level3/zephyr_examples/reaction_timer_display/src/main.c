/*
 * Shock Timer with LCD Display
 * Board: Arduino Nano 33 BLE
 * Framework: Zephyr RTOS
 * 
 * Functionality:
 * - Button press starts timer
 * - Shock sensor detection stops timer
 * - Display elapsed time in ms on LCD1602
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* LCD1602 GPIO aliases from device tree */
#define LCD_D7_NODE DT_ALIAS(d_7)
#define LCD_D6_NODE DT_ALIAS(d_6)
#define LCD_D5_NODE DT_ALIAS(d_5)
#define LCD_D4_NODE DT_ALIAS(d_4)
#define LCD_RS_NODE DT_ALIAS(rs)
#define LCD_E_NODE  DT_ALIAS(e)

/* Shock sensor GPIO alias from device tree */
#define SHOCK_SENSOR_NODE DT_ALIAS(shock_sensor)

/* Button GPIO - using onboard button */
#define BUTTON_NODE DT_ALIAS(my_button)

/* LCD GPIO specs */
static const struct gpio_dt_spec lcd_d7 = GPIO_DT_SPEC_GET(LCD_D7_NODE, gpios);
static const struct gpio_dt_spec lcd_d6 = GPIO_DT_SPEC_GET(LCD_D6_NODE, gpios);
static const struct gpio_dt_spec lcd_d5 = GPIO_DT_SPEC_GET(LCD_D5_NODE, gpios);
static const struct gpio_dt_spec lcd_d4 = GPIO_DT_SPEC_GET(LCD_D4_NODE, gpios);
static const struct gpio_dt_spec lcd_rs = GPIO_DT_SPEC_GET(LCD_RS_NODE, gpios);
static const struct gpio_dt_spec lcd_e  = GPIO_DT_SPEC_GET(LCD_E_NODE, gpios);

/* Sensor and button specs */
static const struct gpio_dt_spec shock_sensor = GPIO_DT_SPEC_GET(SHOCK_SENSOR_NODE, gpios);
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(BUTTON_NODE, gpios);

/* Timer state */
static volatile bool timer_running = false;
static volatile int64_t start_time_ms = 0;
static volatile int64_t elapsed_time_ms = 0;

/* Button callback data */
static struct gpio_callback button_cb_data;
static struct k_work button_work;

/* Shock sensor callback data */
static struct gpio_callback shock_cb_data;
static struct k_work shock_work;

/* LCD timing delays (microseconds) */
#define LCD_ENABLE_DELAY_US 1
#define LCD_CMD_DELAY_US 50
#define LCD_INIT_DELAY_MS 50

/* LCD Commands */
#define LCD_CLEAR_DISPLAY 0x01
#define LCD_RETURN_HOME 0x02
#define LCD_ENTRY_MODE_SET 0x04
#define LCD_DISPLAY_CONTROL 0x08
#define LCD_FUNCTION_SET 0x20
#define LCD_SET_DDRAM_ADDR 0x80

/* LCD Function Set bits */
#define LCD_4BIT_MODE 0x00
#define LCD_2LINE 0x08
#define LCD_5x8DOTS 0x00

/* LCD Display Control bits */
#define LCD_DISPLAY_ON 0x04
#define LCD_CURSOR_OFF 0x00
#define LCD_BLINK_OFF 0x00

/* LCD Entry Mode bits */
#define LCD_ENTRY_LEFT 0x02
#define LCD_ENTRY_SHIFT_DECREMENT 0x00

/* LCD helper functions */
static void lcd_pulse_enable(void)
{
    gpio_pin_set_dt(&lcd_e, 1);
    k_busy_wait(LCD_ENABLE_DELAY_US);
    gpio_pin_set_dt(&lcd_e, 0);
    k_busy_wait(LCD_ENABLE_DELAY_US);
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
    
    /* Send high nibble */
    lcd_write_nibble(value >> 4);
    
    /* Send low nibble */
    lcd_write_nibble(value & 0x0F);
    
    k_busy_wait(LCD_CMD_DELAY_US);
}

static void lcd_command(uint8_t cmd)
{
    lcd_write_byte(cmd, false);
}

static void lcd_data(uint8_t data)
{
    lcd_write_byte(data, true);
}

static void lcd_init(void)
{
    /* Wait for LCD to power up */
    k_msleep(LCD_INIT_DELAY_MS);
    
    /* Initialize in 4-bit mode */
    gpio_pin_set_dt(&lcd_rs, 0);
    gpio_pin_set_dt(&lcd_e, 0);
    
    /* Initialization sequence for 4-bit mode */
    lcd_write_nibble(0x03);
    k_msleep(5);
    lcd_write_nibble(0x03);
    k_busy_wait(150);
    lcd_write_nibble(0x03);
    k_busy_wait(150);
    lcd_write_nibble(0x02);  /* Set to 4-bit mode */
    k_busy_wait(150);
    
    /* Function set: 4-bit, 2 lines, 5x8 dots */
    lcd_command(LCD_FUNCTION_SET | LCD_4BIT_MODE | LCD_2LINE | LCD_5x8DOTS);
    
    /* Display control: display on, cursor off, blink off */
    lcd_command(LCD_DISPLAY_CONTROL | LCD_DISPLAY_ON | LCD_CURSOR_OFF | LCD_BLINK_OFF);
    
    /* Clear display */
    lcd_command(LCD_CLEAR_DISPLAY);
    k_msleep(2);
    
    /* Entry mode: increment, no shift */
    lcd_command(LCD_ENTRY_MODE_SET | LCD_ENTRY_LEFT | LCD_ENTRY_SHIFT_DECREMENT);
}

static void lcd_clear(void)
{
    lcd_command(LCD_CLEAR_DISPLAY);
    k_msleep(2);
}

static void lcd_set_cursor(uint8_t col, uint8_t row)
{
    uint8_t row_offsets[] = {0x00, 0x40};
    if (row > 1) row = 1;
    lcd_command(LCD_SET_DDRAM_ADDR | (col + row_offsets[row]));
}

static void lcd_print(const char *str)
{
    while (*str) {
        lcd_data(*str++);
    }
}

static void lcd_print_number(int32_t num)
{
    char buffer[12];
    snprintk(buffer, sizeof(buffer), "%d", num);
    lcd_print(buffer);
}

/* Button work handler */
static void button_work_handler(struct k_work *work)
{
    if (!timer_running) {
        /* Start timer */
        timer_running = true;
        start_time_ms = k_uptime_get();
        elapsed_time_ms = 0;
        
        lcd_clear();
        lcd_set_cursor(0, 0);
        lcd_print("Timer Started");
        lcd_set_cursor(0, 1);
        lcd_print("Waiting...");
        
        printk("Timer started\n");
    }
}

/* Button ISR */
static void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    k_work_submit(&button_work);
}

/* Shock sensor work handler */
static void shock_work_handler(struct k_work *work)
{
    if (timer_running) {
        /* Stop timer */
        int64_t stop_time_ms = k_uptime_get();
        elapsed_time_ms = stop_time_ms - start_time_ms;
        timer_running = false;
        
        /* Display result */
        lcd_clear();
        lcd_set_cursor(0, 0);
        lcd_print("Shock Detected!");
        lcd_set_cursor(0, 1);
        lcd_print("Time: ");
        lcd_print_number((int32_t)elapsed_time_ms);
        lcd_print(" ms");
        
        printk("Shock detected! Elapsed time: %lld ms\n", elapsed_time_ms);
    }
}

/* Shock sensor ISR */
static void shock_detected(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    k_work_submit(&shock_work);
}

/* GPIO initialization */
static int init_gpio(void)
{
    int ret;
    
    /* Initialize LCD GPIOs */
    if (!gpio_is_ready_dt(&lcd_d7) || !gpio_is_ready_dt(&lcd_d6) ||
        !gpio_is_ready_dt(&lcd_d5) || !gpio_is_ready_dt(&lcd_d4) ||
        !gpio_is_ready_dt(&lcd_rs) || !gpio_is_ready_dt(&lcd_e)) {
        printk("LCD GPIO devices not ready\n");
        return -1;
    }
    
    ret = gpio_pin_configure_dt(&lcd_d7, GPIO_OUTPUT_INACTIVE);
    ret |= gpio_pin_configure_dt(&lcd_d6, GPIO_OUTPUT_INACTIVE);
    ret |= gpio_pin_configure_dt(&lcd_d5, GPIO_OUTPUT_INACTIVE);
    ret |= gpio_pin_configure_dt(&lcd_d4, GPIO_OUTPUT_INACTIVE);
    ret |= gpio_pin_configure_dt(&lcd_rs, GPIO_OUTPUT_INACTIVE);
    ret |= gpio_pin_configure_dt(&lcd_e, GPIO_OUTPUT_INACTIVE);
    
    if (ret < 0) {
        printk("Error configuring LCD GPIOs\n");
        return ret;
    }
    
    /* Initialize button */
    if (!gpio_is_ready_dt(&button)) {
        printk("Button device not ready\n");
        return -1;
    }
    
    ret = gpio_pin_configure_dt(&button, GPIO_INPUT);
    if (ret < 0) {
        printk("Error configuring button\n");
        return ret;
    }
    
    ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_FALLING);
    if (ret < 0) {
        printk("Error configuring button interrupt\n");
        return ret;
    }
    
    gpio_init_callback(&button_cb_data, button_pressed, BIT(button.pin));
    ret = gpio_add_callback(button.port, &button_cb_data);
    if (ret < 0) {
        printk("Error adding button callback\n");
        return ret;
    }
    
    /* Initialize shock sensor */
    if (!gpio_is_ready_dt(&shock_sensor)) {
        printk("Shock sensor device not ready\n");
        return -1;
    }
    
    ret = gpio_pin_configure_dt(&shock_sensor, GPIO_INPUT);
    if (ret < 0) {
        printk("Error configuring shock sensor\n");
        return ret;
    }
    
    ret = gpio_pin_interrupt_configure_dt(&shock_sensor, GPIO_INT_EDGE_RISING);
    if (ret < 0) {
        printk("Error configuring shock sensor interrupt\n");
        return ret;
    }
    
    gpio_init_callback(&shock_cb_data, shock_detected, BIT(shock_sensor.pin));
    ret = gpio_add_callback(shock_sensor.port, &shock_cb_data);
    if (ret < 0) {
        printk("Error adding shock sensor callback\n");
        return ret;
    }
    
    return 0;
}

int main(void)
{
    int ret;
    
    printk("Shock Timer Application\n");
    printk("Board: Arduino Nano 33 BLE\n");
    printk("Framework: Zephyr RTOS\n\n");
    
    /* Initialize work queues */
    k_work_init(&button_work, button_work_handler);
    k_work_init(&shock_work, shock_work_handler);
    
    /* Initialize GPIOs */
    ret = init_gpio();
    if (ret < 0) {
        printk("GPIO initialization failed\n");
        return ret;
    }
    
    /* Initialize LCD */
    lcd_init();
    
    /* Display welcome message */
    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print("Shock Timer");
    lcd_set_cursor(0, 1);
    lcd_print("Press to Start");
    
    printk("System initialized\n");
    printk("Press button to start timer\n");
    printk("Shock sensor will stop timer\n\n");
    
    /* Main loop */
    while (1) {
        k_sleep(K_FOREVER);
    }
    
    return 0;
}