#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Password configuration */
#define PASSWORD_LENGTH 4
static const char correct_password[PASSWORD_LENGTH] = {'1', '2', '3', '4'};
static char input_password[PASSWORD_LENGTH];
static int input_index = 0;

/* Keypad matrix mapping */
static const char keypad_keys[4][4] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}
};

/* GPIO device tree specs - Keypad */
static const struct gpio_dt_spec row_pins[4] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(row_1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_3), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_4), gpios)
};

static const struct gpio_dt_spec col_pins[4] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(col_1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_3), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_4), gpios)
};

/* GPIO device tree specs - Relay */
static const struct gpio_dt_spec relay = GPIO_DT_SPEC_GET(DT_ALIAS(lock_relay), gpios);

/* GPIO device tree specs - LCD1602 */
static const struct gpio_dt_spec lcd_rs = GPIO_DT_SPEC_GET(DT_ALIAS(rs), gpios);
static const struct gpio_dt_spec lcd_e = GPIO_DT_SPEC_GET(DT_ALIAS(e), gpios);
static const struct gpio_dt_spec lcd_d4 = GPIO_DT_SPEC_GET(DT_ALIAS(d_4), gpios);
static const struct gpio_dt_spec lcd_d5 = GPIO_DT_SPEC_GET(DT_ALIAS(d_5), gpios);
static const struct gpio_dt_spec lcd_d6 = GPIO_DT_SPEC_GET(DT_ALIAS(d_6), gpios);
static const struct gpio_dt_spec lcd_d7 = GPIO_DT_SPEC_GET(DT_ALIAS(d_7), gpios);

/* LCD Functions */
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

static void lcd_send_byte(uint8_t data, bool is_data)
{
    gpio_pin_set_dt(&lcd_rs, is_data ? 1 : 0);
    lcd_write_nibble(data >> 4);
    lcd_write_nibble(data & 0x0F);
}

static void lcd_command(uint8_t cmd)
{
    lcd_send_byte(cmd, false);
    k_msleep(2);
}

static void lcd_data(uint8_t data)
{
    lcd_send_byte(data, true);
}

static void lcd_init(void)
{
    /* Configure LCD GPIO pins as outputs */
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

static void lcd_set_cursor(uint8_t row, uint8_t col)
{
    uint8_t address = (row == 0) ? 0x00 : 0x40;
    address += col;
    lcd_command(0x80 | address);
}

static void lcd_print(const char *str)
{
    while (*str) {
        lcd_data(*str++);
    }
}

/* Keypad Functions */
static int keypad_init(void)
{
    int ret;

    /* Configure row pins as outputs (HIGH by default) */
    for (int i = 0; i < 4; i++) {
        if (!gpio_is_ready_dt(&row_pins[i])) {
            printk("Row pin %d not ready\n", i);
            return -1;
        }
        ret = gpio_pin_configure_dt(&row_pins[i], GPIO_OUTPUT_ACTIVE);
        if (ret < 0) {
            printk("Error configuring row pin %d\n", i);
            return ret;
        }
    }

    /* Configure column pins as inputs with pull-up */
    for (int i = 0; i < 4; i++) {
        if (!gpio_is_ready_dt(&col_pins[i])) {
            printk("Column pin %d not ready\n", i);
            return -1;
        }
        ret = gpio_pin_configure_dt(&col_pins[i], GPIO_INPUT | GPIO_PULL_UP);
        if (ret < 0) {
            printk("Error configuring column pin %d\n", i);
            return ret;
        }
    }

    return 0;
}

static char keypad_scan(void)
{
    for (int row = 0; row < 4; row++) {
        /* Set current row LOW */
        gpio_pin_set_dt(&row_pins[row], 0);
        k_usleep(10);

        /* Check all columns */
        for (int col = 0; col < 4; col++) {
            if (gpio_pin_get_dt(&col_pins[col]) == 0) {
                /* Key pressed at (row, col) */
                char key = keypad_keys[row][col];

                /* Wait for key release with debouncing */
                k_msleep(50);
                while (gpio_pin_get_dt(&col_pins[col]) == 0) {
                    k_msleep(10);
                }
                k_msleep(50);

                /* Set row back HIGH */
                gpio_pin_set_dt(&row_pins[row], 1);

                return key;
            }
        }

        /* Set row back HIGH */
        gpio_pin_set_dt(&row_pins[row], 1);
    }

    return '\0';
}

/* Display Functions */
static void display_input(void)
{
    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print("Input: ");

    /* Display asterisks for entered digits */
    for (int i = 0; i < input_index; i++) {
        lcd_data('*');
    }
}

static void display_result(bool success)
{
    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print("Input: ");

    /* Display asterisks */
    for (int i = 0; i < PASSWORD_LENGTH; i++) {
        lcd_data('*');
    }

    lcd_set_cursor(1, 0);
    if (success) {
        lcd_print("Status: Success");
    } else {
        lcd_print("Status: Fail");
    }
}

/* Password Verification */
static bool verify_password(void)
{
    for (int i = 0; i < PASSWORD_LENGTH; i++) {
        if (input_password[i] != correct_password[i]) {
            return false;
        }
    }
    return true;
}

/* Main Application */
int main(void)
{
    int ret;

    printk("Safe Lock System Starting...\n");

    /* Initialize relay */
    if (!gpio_is_ready_dt(&relay)) {
        printk("Relay device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&relay, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error configuring relay\n");
        return ret;
    }

    /* Initialize keypad */
    ret = keypad_init();
    if (ret < 0) {
        printk("Keypad initialization failed\n");
        return ret;
    }

    /* Initialize LCD */
    lcd_init();
    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_print("Safe Lock Ready");
    lcd_set_cursor(1, 0);
    lcd_print("Enter Password:");

    printk("System initialized successfully\n");

    k_msleep(2000);
    display_input();

    /* Main loop */
    while (1) {
        char key = keypad_scan();

        if (key != '\0') {
            printk("Key pressed: %c\n", key);

            /* Only accept numeric keys for password */
            if (key >= '0' && key <= '9') {
                /* Store input */
                input_password[input_index] = key;
                input_index++;

                /* Update display */
                display_input();

                /* Check if password complete */
                if (input_index == PASSWORD_LENGTH) {
                    k_msleep(500);

                    /* Verify password */
                    bool success = verify_password();

                    /* Display result */
                    display_result(success);

                    if (success) {
                        printk("Access Granted!\n");
                        /* Unlock relay */
                        gpio_pin_set_dt(&relay, 1);
                        k_msleep(3000);
                        /* Lock relay */
                        gpio_pin_set_dt(&relay, 0);
                    } else {
                        printk("Access Denied!\n");
                        k_msleep(2000);
                    }

                    /* Reset input */
                    input_index = 0;
                    for (int i = 0; i < PASSWORD_LENGTH; i++) {
                        input_password[i] = '\0';
                    }

                    /* Reset display */
                    lcd_clear();
                    lcd_set_cursor(0, 0);
                    lcd_print("Enter Password:");
                    k_msleep(1000);
                    display_input();
                }
            } else if (key == '*') {
                /* Clear button - reset input */
                printk("Input cleared\n");
                input_index = 0;
                for (int i = 0; i < PASSWORD_LENGTH; i++) {
                    input_password[i] = '\0';
                }
                display_input();
            }
        }

        k_msleep(50);
    }

    return 0;
}