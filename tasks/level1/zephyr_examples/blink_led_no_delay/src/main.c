#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get LED from device tree alias */
#define LED_NODE DT_ALIAS(my_led)
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(LED_NODE, gpios);

/* Timer for non-blocking LED blink */
static struct k_timer blink_timer;

/* Timer callback handler - toggles LED */
void blink_timer_handler(struct k_timer *timer_id)
{
    gpio_pin_toggle_dt(&led);
}

int main(void)
{
    int ret;

    printk("Arduino Nano 33 BLE - LED Blink Example\n");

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

    /* Initialize timer */
    k_timer_init(&blink_timer, blink_timer_handler, NULL);

    /* Start timer: 500ms period for 1 Hz blink (toggle every 500ms) */
    k_timer_start(&blink_timer, K_MSEC(500), K_MSEC(500));

    printk("LED blinking at 1 Hz (non-blocking)\n");

    /* Main loop - sleep forever, timer handles LED blinking */
    while (1) {
        k_sleep(K_FOREVER);
    }

    return 0;
}