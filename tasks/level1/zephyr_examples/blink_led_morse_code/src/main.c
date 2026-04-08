#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get LED from device tree alias */
#define LED_NODE DT_ALIAS(my_led)
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(LED_NODE, gpios);

/* Morse code timing (in milliseconds) */
#define DOT_DURATION_MS     200
#define DASH_DURATION_MS    (3 * DOT_DURATION_MS)
#define SYMBOL_GAP_MS       DOT_DURATION_MS
#define LETTER_GAP_MS       (3 * DOT_DURATION_MS)
#define WORD_GAP_MS         (7 * DOT_DURATION_MS)

/* Function to blink a dot */
static void morse_dot(void)
{
    gpio_pin_set_dt(&led, 1);
    k_sleep(K_MSEC(DOT_DURATION_MS));
    gpio_pin_set_dt(&led, 0);
}

/* Function to blink a dash */
static void morse_dash(void)
{
    gpio_pin_set_dt(&led, 1);
    k_sleep(K_MSEC(DASH_DURATION_MS));
    gpio_pin_set_dt(&led, 0);
}

/* Function to send letter S (dot-dot-dot) */
static void morse_s(void)
{
    morse_dot();
    k_sleep(K_MSEC(SYMBOL_GAP_MS));
    morse_dot();
    k_sleep(K_MSEC(SYMBOL_GAP_MS));
    morse_dot();
}

/* Function to send letter O (dash-dash-dash) */
static void morse_o(void)
{
    morse_dash();
    k_sleep(K_MSEC(SYMBOL_GAP_MS));
    morse_dash();
    k_sleep(K_MSEC(SYMBOL_GAP_MS));
    morse_dash();
}

/* Function to send SOS */
static void morse_sos(void)
{
    printk("Sending SOS...\n");
    
    /* S */
    morse_s();
    k_sleep(K_MSEC(LETTER_GAP_MS));
    
    /* O */
    morse_o();
    k_sleep(K_MSEC(LETTER_GAP_MS));
    
    /* S */
    morse_s();
    k_sleep(K_MSEC(WORD_GAP_MS));
    
    printk("SOS sent\n");
}

int main(void)
{
    int ret;

    printk("Arduino Nano 33 BLE - SOS Morse Code\n");

    /* Check if LED device is ready */
    if (!gpio_is_ready_dt(&led)) {
        printk("Error: LED device not ready\n");
        return -1;
    }

    /* Configure LED as output */
    ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure LED pin\n");
        return -1;
    }

    printk("LED configured successfully\n");
    printk("Starting SOS pattern...\n");

    /* Continuously send SOS */
    while (1) {
        morse_sos();
    }

    return 0;
}