#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get LED devices from device tree aliases */
#define LED1_NODE DT_ALIAS(my_led_1)
#define LED2_NODE DT_ALIAS(my_led_2)

static const struct gpio_dt_spec led1 = GPIO_DT_SPEC_GET(LED1_NODE, gpios);
static const struct gpio_dt_spec led2 = GPIO_DT_SPEC_GET(LED2_NODE, gpios);

/* Timer structures for non-blocking LED control */
static struct k_timer timer_led1;
static struct k_timer timer_led2;

/* Timer callback for LED1 - 1 Hz (500ms period for toggle) */
void timer_led1_handler(struct k_timer *timer)
{
    gpio_pin_toggle_dt(&led1);
}

/* Timer callback for LED2 - 2 Hz (250ms period for toggle) */
void timer_led2_handler(struct k_timer *timer)
{
    gpio_pin_toggle_dt(&led2);
}

int main(void)
{
    int ret;

    printk("Arduino Nano 33 BLE - Dual LED Blink Example\n");
    printk("LED1: 1 Hz, LED2: 2 Hz\n");

    /* Configure LED1 */
    if (!gpio_is_ready_dt(&led1)) {
        printk("Error: LED1 device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&led1, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure LED1 (error %d)\n", ret);
        return -1;
    }

    /* Configure LED2 */
    if (!gpio_is_ready_dt(&led2)) {
        printk("Error: LED2 device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&led2, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure LED2 (error %d)\n", ret);
        return -1;
    }

    printk("LEDs configured successfully\n");

    /* Initialize timers */
    k_timer_init(&timer_led1, timer_led1_handler, NULL);
    k_timer_init(&timer_led2, timer_led2_handler, NULL);

    /* Start LED1 timer - 1 Hz (toggle every 500ms) */
    k_timer_start(&timer_led1, K_MSEC(500), K_MSEC(500));
    printk("LED1 timer started at 1 Hz\n");

    /* Start LED2 timer - 2 Hz (toggle every 250ms) */
    k_timer_start(&timer_led2, K_MSEC(250), K_MSEC(250));
    printk("LED2 timer started at 2 Hz\n");

    printk("System running - LEDs blinking at different frequencies\n");

    /* Main loop - sleep forever, timers handle LED blinking */
    while (1) {
        k_sleep(K_FOREVER);
    }

    return 0;
}