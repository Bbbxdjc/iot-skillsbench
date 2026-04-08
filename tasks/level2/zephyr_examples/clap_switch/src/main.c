/*
 * Sound Activated Relay - Arduino Nano 33 BLE + Zephyr RTOS
 * 
 * Description:
 * - Digital sound sensor triggers GPIO interrupt on HIGH (sound detected)
 * - Each sound detection toggles relay state (ON/OFF)
 * - Uses device tree aliases: sound-sensor, lock-relay
 * - Implements software debouncing to prevent false triggers
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get GPIO specs from device tree aliases */
#define SOUND_SENSOR_NODE DT_ALIAS(sound_sensor)
#define LOCK_RELAY_NODE DT_ALIAS(lock_relay)

static const struct gpio_dt_spec sound_sensor = GPIO_DT_SPEC_GET(SOUND_SENSOR_NODE, gpios);
static const struct gpio_dt_spec lock_relay = GPIO_DT_SPEC_GET(LOCK_RELAY_NODE, gpios);

/* Debouncing configuration */
#define DEBOUNCE_DELAY_MS 200

/* GPIO callback and work queue for debouncing */
static struct gpio_callback sound_sensor_cb_data;
static struct k_work_delayable sound_work;

/* Relay state */
static volatile bool relay_state = false;

/**
 * Work handler - processes sound detection after debounce delay
 * Runs in work queue context, not ISR
 */
static void sound_work_handler(struct k_work *work)
{
    /* Toggle relay state */
    relay_state = !relay_state;
    gpio_pin_set_dt(&lock_relay, relay_state);

    printk("Sound detected! Relay is now %s\n", relay_state ? "ON" : "OFF");
}

/**
 * GPIO interrupt handler - triggered when sound sensor goes HIGH
 * Keeps ISR minimal - schedules work with debounce delay
 */
static void sound_sensor_isr(const struct device *dev, 
                             struct gpio_callback *cb, 
                             uint32_t pins)
{
    /* Schedule work with debounce delay */
    k_work_reschedule(&sound_work, K_MSEC(DEBOUNCE_DELAY_MS));
}

/**
 * Initialize sound sensor GPIO with interrupt
 */
static int setup_sound_sensor(void)
{
    int ret;

    /* Check if device is ready */
    if (!gpio_is_ready_dt(&sound_sensor)) {
        printk("Error: Sound sensor device not ready\n");
        return -ENODEV;
    }

    /* Configure as input */
    ret = gpio_pin_configure_dt(&sound_sensor, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: Failed to configure sound sensor pin (%d)\n", ret);
        return ret;
    }

    /* Configure interrupt on rising edge (sound detected = HIGH) */
    ret = gpio_pin_interrupt_configure_dt(&sound_sensor, GPIO_INT_EDGE_RISING);
    if (ret < 0) {
        printk("Error: Failed to configure sound sensor interrupt (%d)\n", ret);
        return ret;
    }

    /* Initialize callback */
    gpio_init_callback(&sound_sensor_cb_data, sound_sensor_isr, BIT(sound_sensor.pin));

    /* Add callback */
    ret = gpio_add_callback(sound_sensor.port, &sound_sensor_cb_data);
    if (ret < 0) {
        printk("Error: Failed to add sound sensor callback (%d)\n", ret);
        return ret;
    }

    printk("Sound sensor configured on pin %d\n", sound_sensor.pin);
    return 0;
}

/**
 * Initialize relay GPIO
 */
static int setup_relay(void)
{
    int ret;

    /* Check if device is ready */
    if (!gpio_is_ready_dt(&lock_relay)) {
        printk("Error: Relay device not ready\n");
        return -ENODEV;
    }

    /* Configure as output, initially OFF */
    ret = gpio_pin_configure_dt(&lock_relay, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure relay pin (%d)\n", ret);
        return ret;
    }

    relay_state = false;
    printk("Relay configured on pin %d (initially OFF)\n", lock_relay.pin);
    return 0;
}

/**
 * Main application entry point
 */
int main(void)
{
    int ret;

    printk("\n=== Sound Activated Relay ===\n");
    printk("Board: Arduino Nano 33 BLE\n");
    printk("Framework: Zephyr RTOS\n\n");

    /* Initialize delayed work for debouncing */
    k_work_init_delayable(&sound_work, sound_work_handler);

    /* Setup relay GPIO */
    ret = setup_relay();
    if (ret < 0) {
        printk("Failed to setup relay, exiting\n");
        return ret;
    }

    /* Setup sound sensor GPIO with interrupt */
    ret = setup_sound_sensor();
    if (ret < 0) {
        printk("Failed to setup sound sensor, exiting\n");
        return ret;
    }

    printk("\nSystem ready!\n");
    printk("Waiting for sound detection...\n");
    printk("Debounce delay: %d ms\n\n", DEBOUNCE_DELAY_MS);

    /* Main loop - sleep forever, interrupts handle everything */
    while (1) {
        k_sleep(K_FOREVER);
    }

    return 0;
}