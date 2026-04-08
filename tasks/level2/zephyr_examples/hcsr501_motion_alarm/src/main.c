#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get devices from device tree */
#define SR501_NODE DT_ALIAS(sr501)
#define BUZZER_NODE DT_ALIAS(my_buzzer)

static const struct gpio_dt_spec sr501 = GPIO_DT_SPEC_GET(SR501_NODE, gpios);
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(BUZZER_NODE, gpios);

/* GPIO callback structure */
static struct gpio_callback sr501_cb_data;

/* Work queue for debouncing and deferred processing */
static struct k_work motion_work;

/* Motion detection state */
static volatile bool motion_detected = false;

/**
 * @brief Work handler for motion detection
 * Runs in work queue context, not ISR
 */
void motion_work_handler(struct k_work *work)
{
    /* Read current state of SR501 sensor */
    int sensor_state = gpio_pin_get_dt(&sr501);
    
    if (sensor_state > 0) {
        /* Motion detected - activate buzzer */
        motion_detected = true;
        gpio_pin_set_dt(&buzzer, 1);
        printk("Motion detected! Buzzer ON\n");
    } else {
        /* No motion - deactivate buzzer */
        motion_detected = false;
        gpio_pin_set_dt(&buzzer, 0);
        printk("Motion cleared. Buzzer OFF\n");
    }
}

/**
 * @brief GPIO interrupt callback for SR501 sensor
 * Triggered on both rising and falling edges
 */
void sr501_interrupt_handler(const struct device *dev, 
                             struct gpio_callback *cb, 
                             uint32_t pins)
{
    /* Submit work to work queue for processing */
    k_work_submit(&motion_work);
}

/**
 * @brief Initialize SR501 motion sensor with interrupt
 */
int setup_sr501_interrupt(void)
{
    int ret;

    /* Check if SR501 device is ready */
    if (!gpio_is_ready_dt(&sr501)) {
        printk("Error: SR501 device not ready\n");
        return -ENODEV;
    }

    /* Configure SR501 as input */
    ret = gpio_pin_configure_dt(&sr501, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: Failed to configure SR501 as input (%d)\n", ret);
        return ret;
    }

    /* Configure interrupt on both edges (motion start and end) */
    ret = gpio_pin_interrupt_configure_dt(&sr501, GPIO_INT_EDGE_BOTH);
    if (ret < 0) {
        printk("Error: Failed to configure SR501 interrupt (%d)\n", ret);
        return ret;
    }

    /* Initialize callback */
    gpio_init_callback(&sr501_cb_data, sr501_interrupt_handler, BIT(sr501.pin));

    /* Add callback to GPIO port */
    ret = gpio_add_callback(sr501.port, &sr501_cb_data);
    if (ret < 0) {
        printk("Error: Failed to add SR501 callback (%d)\n", ret);
        return ret;
    }

    printk("SR501 motion sensor interrupt configured successfully\n");
    return 0;
}

/**
 * @brief Initialize buzzer GPIO
 */
int setup_buzzer(void)
{
    int ret;

    /* Check if buzzer device is ready */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Error: Buzzer device not ready\n");
        return -ENODEV;
    }

    /* Configure buzzer as output, initially OFF */
    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure buzzer as output (%d)\n", ret);
        return ret;
    }

    printk("Buzzer configured successfully\n");
    return 0;
}

/**
 * @brief Main application entry point
 */
int main(void)
{
    int ret;

    printk("=== Arduino Nano 33 BLE Motion Alarm ===\n");
    printk("HC-SR501 PIR Sensor + Active Buzzer\n\n");

    /* Initialize work queue for motion detection */
    k_work_init(&motion_work, motion_work_handler);

    /* Setup buzzer */
    ret = setup_buzzer();
    if (ret < 0) {
        printk("Failed to setup buzzer, exiting\n");
        return ret;
    }

    /* Setup SR501 motion sensor with interrupt */
    ret = setup_sr501_interrupt();
    if (ret < 0) {
        printk("Failed to setup SR501 sensor, exiting\n");
        return ret;
    }

    printk("\nMotion alarm system ready!\n");
    printk("Waiting for motion detection...\n\n");

    /* Main loop - system runs on interrupts */
    while (1) {
        /* Sleep to save power - interrupts will wake the system */
        k_sleep(K_FOREVER);
    }

    return 0;
}