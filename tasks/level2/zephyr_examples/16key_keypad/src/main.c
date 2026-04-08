#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get GPIO specs from device tree aliases */
static const struct gpio_dt_spec row_pins[4] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(row_1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_3), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(row_4), gpios),
};

static const struct gpio_dt_spec col_pins[4] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(col_1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_3), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(col_4), gpios),
};

/* Keypad character mapping */
static const char keypad_map[4][4] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}
};

/* Debouncing variables */
static char last_key = '\0';
static uint32_t last_press_time = 0;
#define DEBOUNCE_DELAY_MS 50

/**
 * Initialize keypad GPIO pins
 * Rows: OUTPUT (HIGH by default)
 * Columns: INPUT with PULL-UP
 */
int keypad_init(void)
{
    int ret;

    /* Configure row pins as output (HIGH) */
    for (int i = 0; i < 4; i++) {
        if (!gpio_is_ready_dt(&row_pins[i])) {
            printk("Error: Row %d GPIO device not ready\n", i + 1);
            return -ENODEV;
        }

        ret = gpio_pin_configure_dt(&row_pins[i], GPIO_OUTPUT_HIGH);
        if (ret < 0) {
            printk("Error: Failed to configure row %d as output\n", i + 1);
            return ret;
        }
    }

    /* Configure column pins as input with pull-up */
    for (int i = 0; i < 4; i++) {
        if (!gpio_is_ready_dt(&col_pins[i])) {
            printk("Error: Column %d GPIO device not ready\n", i + 1);
            return -ENODEV;
        }

        ret = gpio_pin_configure_dt(&col_pins[i], GPIO_INPUT | GPIO_PULL_UP);
        if (ret < 0) {
            printk("Error: Failed to configure column %d as input\n", i + 1);
            return ret;
        }
    }

    printk("Keypad initialized successfully\n");
    return 0;
}

/**
 * Scan keypad matrix to detect pressed key
 * Returns: Character of pressed key, or '\0' if no key pressed
 */
char keypad_scan(void)
{
    uint32_t current_time = k_uptime_get_32();

    /* Scan each row */
    for (int row = 0; row < 4; row++) {
        /* Set current row LOW */
        gpio_pin_set_dt(&row_pins[row], 0);

        /* Small delay for signal stabilization */
        k_busy_wait(10);

        /* Check all columns */
        for (int col = 0; col < 4; col++) {
            /* If column reads LOW, key is pressed */
            if (gpio_pin_get_dt(&col_pins[col]) == 0) {
                char key = keypad_map[row][col];

                /* Debouncing: Check if enough time has passed since last press */
                if (key != last_key || (current_time - last_press_time) > DEBOUNCE_DELAY_MS) {
                    last_key = key;
                    last_press_time = current_time;

                    /* Wait for key release */
                    while (gpio_pin_get_dt(&col_pins[col]) == 0) {
                        k_sleep(K_MSEC(10));
                    }

                    /* Set row back HIGH before returning */
                    gpio_pin_set_dt(&row_pins[row], 1);

                    return key;
                }
            }
        }

        /* Set row back HIGH */
        gpio_pin_set_dt(&row_pins[row], 1);
    }

    return '\0';  /* No key pressed */
}

/**
 * Main application entry point
 */
int main(void)
{
    int ret;

    printk("=== Arduino Nano 33 BLE - 4x4 Keypad Scanner ===\n");
    printk("Initializing keypad...\n");

    /* Initialize keypad */
    ret = keypad_init();
    if (ret < 0) {
        printk("Failed to initialize keypad (error %d)\n", ret);
        return ret;
    }

    printk("Keypad ready. Press any key...\n\n");

    /* Main scanning loop */
    while (1) {
        char key = keypad_scan();

        if (key != '\0') {
            printk("Key pressed: %c\n", key);
        }

        /* Scan rate: 50ms */
        k_sleep(K_MSEC(50));
    }

    return 0;
}