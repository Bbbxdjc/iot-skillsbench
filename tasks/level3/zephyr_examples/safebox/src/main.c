/*
 * Nano 33 BLE Keypad Safebox
 * 
 * 4x4 Matrix Keypad Password Entry System
 * Password: "1234"
 * Unlocks relay when correct password is entered
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Password configuration */
#define PASSWORD_LENGTH 4
static const char correct_password[PASSWORD_LENGTH] = {'1', '2', '3', '4'};
static char input_password[PASSWORD_LENGTH];
static int input_index = 0;

/* Relay unlock duration */
#define UNLOCK_DURATION_MS 3000

/* Debounce configuration */
#define DEBOUNCE_DELAY_MS 50

/* Keypad layout */
static const char keypad_keys[4][4] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}
};

/* GPIO device tree specs */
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

static const struct gpio_dt_spec relay = GPIO_DT_SPEC_GET(DT_ALIAS(lock_relay), gpios);

/* Initialize keypad GPIO pins */
static int keypad_init(void)
{
    int ret;

    /* Configure row pins as output (HIGH by default) */
    for (int i = 0; i < 4; i++) {
        if (!gpio_is_ready_dt(&row_pins[i])) {
            printk("Error: Row %d GPIO device not ready\n", i + 1);
            return -1;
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
            return -1;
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

/* Initialize relay GPIO */
static int relay_init(void)
{
    int ret;

    if (!gpio_is_ready_dt(&relay)) {
        printk("Error: Relay GPIO device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&relay, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure relay GPIO\n");
        return ret;
    }

    printk("Relay initialized (locked)\n");
    return 0;
}

/* Scan keypad for key press with debouncing */
static char keypad_scan(void)
{
    static uint32_t last_key_time = 0;
    static char last_key = '\0';

    for (int row = 0; row < 4; row++) {
        /* Set current row LOW */
        gpio_pin_set_dt(&row_pins[row], 0);

        /* Small delay for signal stabilization */
        k_usleep(10);

        /* Check all columns */
        for (int col = 0; col < 4; col++) {
            if (gpio_pin_get_dt(&col_pins[col]) == 0) {
                /* Key pressed at (row, col) */
                char key = keypad_keys[row][col];

                /* Debouncing: check if enough time has passed since last key */
                uint32_t current_time = k_uptime_get_32();
                if (key != last_key || (current_time - last_key_time) > DEBOUNCE_DELAY_MS) {
                    last_key = key;
                    last_key_time = current_time;

                    /* Wait for key release */
                    while (gpio_pin_get_dt(&col_pins[col]) == 0) {
                        k_sleep(K_MSEC(10));
                    }

                    /* Set row back HIGH */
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

/* Unlock the safebox */
static void unlock_safebox(void)
{
    printk("\n*** ACCESS GRANTED ***\n");
    printk("Unlocking safebox...\n");

    /* Activate relay (unlock) */
    gpio_pin_set_dt(&relay, 1);

    /* Keep unlocked for specified duration */
    k_sleep(K_MSEC(UNLOCK_DURATION_MS));

    /* Deactivate relay (lock) */
    gpio_pin_set_dt(&relay, 0);

    printk("Safebox locked\n\n");
}

/* Verify password */
static bool verify_password(void)
{
    for (int i = 0; i < PASSWORD_LENGTH; i++) {
        if (input_password[i] != correct_password[i]) {
            return false;
        }
    }
    return true;
}

/* Reset password input */
static void reset_password_input(void)
{
    input_index = 0;
    printk("\nEnter password: ");
}

/* Process key input */
static void process_key(char key)
{
    /* Handle special keys */
    if (key == '*') {
        /* Clear/Reset key */
        printk("\nPassword cleared\n");
        reset_password_input();
        return;
    }

    if (key == '#') {
        /* Submit key - check password if enough digits entered */
        if (input_index == PASSWORD_LENGTH) {
            printk("\n");
            if (verify_password()) {
                unlock_safebox();
            } else {
                printk("*** ACCESS DENIED ***\n");
                printk("Incorrect password\n");
            }
            reset_password_input();
        } else {
            printk("\nPassword too short (need %d digits)\n", PASSWORD_LENGTH);
            reset_password_input();
        }
        return;
    }

    /* Only accept numeric keys for password */
    if (key >= '0' && key <= '9') {
        if (input_index < PASSWORD_LENGTH) {
            input_password[input_index] = key;
            input_index++;
            printk("*");  /* Display asterisk for security */

            /* Auto-submit when password length reached */
            if (input_index == PASSWORD_LENGTH) {
                printk("\n");
                if (verify_password()) {
                    unlock_safebox();
                } else {
                    printk("*** ACCESS DENIED ***\n");
                    printk("Incorrect password\n");
                }
                reset_password_input();
            }
        }
    } else {
        /* Ignore non-numeric keys (A, B, C, D) */
        printk("\n[Invalid key - use 0-9 only]\n");
        printk("Enter password: ");
        for (int i = 0; i < input_index; i++) {
            printk("*");
        }
    }
}

/* Main function */
int main(void)
{
    int ret;

    printk("\n=================================\n");
    printk("  Nano 33 BLE Keypad Safebox\n");
    printk("=================================\n\n");

    /* Initialize relay */
    ret = relay_init();
    if (ret < 0) {
        printk("Failed to initialize relay\n");
        return ret;
    }

    /* Initialize keypad */
    ret = keypad_init();
    if (ret < 0) {
        printk("Failed to initialize keypad\n");
        return ret;
    }

    printk("\nSafebox ready!\n");
    printk("Password length: %d digits\n", PASSWORD_LENGTH);
    printk("Press '*' to clear\n");
    printk("Press '#' to submit (or auto-submit after %d digits)\n\n", PASSWORD_LENGTH);

    reset_password_input();

    /* Main loop - scan keypad continuously */
    while (1) {
        char key = keypad_scan();

        if (key != '\0') {
            process_key(key);
        }

        /* Small delay to reduce CPU usage */
        k_sleep(K_MSEC(50));
    }

    return 0;
}