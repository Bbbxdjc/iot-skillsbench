/*
 * nano33ble_button_timer_led_buzzer - Main Application
 * 
 * Button press cycles LED frequency: 1Hz -> 2Hz -> 4Hz -> OFF -> repeat
 * Buzzer sounds on each button press
 * 
 * Hardware:
 * - Button on GPIO (my-button alias in device tree)
 * - LED on GPIO (my-led alias in device tree)
 * - Buzzer on GPIO (my-buzzer alias in device tree)
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get devices from device tree aliases */
#define BUTTON_NODE DT_ALIAS(my_button)
#define LED_NODE DT_ALIAS(my_led)
#define BUZZER_NODE DT_ALIAS(my_buzzer)

/* GPIO specifications from device tree */
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(BUTTON_NODE, gpios);
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(LED_NODE, gpios);
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(BUZZER_NODE, gpios);

/* Button interrupt callback data */
static struct gpio_callback button_cb_data;

/* Work queue for button debouncing */
static struct k_work_delayable button_work;

/* Timer for LED toggling */
static struct k_timer led_timer;

/* Frequency state machine */
typedef enum {
    FREQ_1HZ = 0,
    FREQ_2HZ = 1,
    FREQ_4HZ = 2,
    FREQ_OFF = 3,
    FREQ_MAX = 4
} freq_state_t;

static freq_state_t current_freq_state = FREQ_OFF;

/* Debounce delay in milliseconds */
#define DEBOUNCE_DELAY_MS 50

/* Buzzer duration in milliseconds */
#define BUZZER_DURATION_MS 100

/* LED timer handler - toggles LED */
void led_timer_handler(struct k_timer *timer_id)
{
    gpio_pin_toggle_dt(&led);
}

/* Buzzer work handler - turns off buzzer after duration */
static struct k_work_delayable buzzer_work;

void buzzer_off_handler(struct k_work *work)
{
    gpio_pin_set_dt(&buzzer, 0);
}

/* Button work handler - processes button press after debounce */
void button_work_handler(struct k_work *work)
{
    /* Sound buzzer to indicate button press */
    gpio_pin_set_dt(&buzzer, 1);
    k_work_reschedule(&buzzer_work, K_MSEC(BUZZER_DURATION_MS));

    /* Cycle through frequency states */
    current_freq_state = (freq_state_t)((current_freq_state + 1) % FREQ_MAX);

    /* Stop current timer */
    k_timer_stop(&led_timer);

    /* Configure timer based on new state */
    switch (current_freq_state) {
        case FREQ_1HZ:
            printk("Button pressed: LED frequency set to 1 Hz\n");
            /* 1 Hz = toggle every 500ms */
            k_timer_start(&led_timer, K_MSEC(500), K_MSEC(500));
            break;

        case FREQ_2HZ:
            printk("Button pressed: LED frequency set to 2 Hz\n");
            /* 2 Hz = toggle every 250ms */
            k_timer_start(&led_timer, K_MSEC(250), K_MSEC(250));
            break;

        case FREQ_4HZ:
            printk("Button pressed: LED frequency set to 4 Hz\n");
            /* 4 Hz = toggle every 125ms */
            k_timer_start(&led_timer, K_MSEC(125), K_MSEC(125));
            break;

        case FREQ_OFF:
            printk("Button pressed: LED turned OFF\n");
            /* Turn off LED and stop timer */
            gpio_pin_set_dt(&led, 0);
            break;

        default:
            break;
    }
}

/* Button ISR - schedules work with debounce delay */
void button_pressed_isr(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    /* Schedule debounced button work */
    k_work_reschedule(&button_work, K_MSEC(DEBOUNCE_DELAY_MS));
}

int main(void)
{
    int ret;

    printk("nano33ble_button_timer_led_buzzer application started\n");

    /* Initialize LED GPIO */
    if (!gpio_is_ready_dt(&led)) {
        printk("Error: LED device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure LED pin\n");
        return -1;
    }

    /* Initialize Buzzer GPIO */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Error: Buzzer device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure buzzer pin\n");
        return -1;
    }

    /* Initialize Button GPIO */
    if (!gpio_is_ready_dt(&button)) {
        printk("Error: Button device not ready\n");
        return -1;
    }

    ret = gpio_pin_configure_dt(&button, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: Failed to configure button pin\n");
        return -1;
    }

    /* Configure button interrupt on falling edge (button press) */
    ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_FALLING);
    if (ret < 0) {
        printk("Error: Failed to configure button interrupt\n");
        return -1;
    }

    /* Initialize button callback */
    gpio_init_callback(&button_cb_data, button_pressed_isr, BIT(button.pin));

    /* Add button callback */
    ret = gpio_add_callback(button.port, &button_cb_data);
    if (ret < 0) {
        printk("Error: Failed to add button callback\n");
        return -1;
    }

    /* Initialize work queues */
    k_work_init_delayable(&button_work, button_work_handler);
    k_work_init_delayable(&buzzer_work, buzzer_off_handler);

    /* Initialize LED timer */
    k_timer_init(&led_timer, led_timer_handler, NULL);

    printk("System initialized successfully\n");
    printk("Press button to cycle LED frequency: 1Hz -> 2Hz -> 4Hz -> OFF\n");
    printk("Buzzer will sound on each button press\n");

    /* Main loop - sleep forever, interrupts handle everything */
    while (1) {
        k_sleep(K_FOREVER);
    }

    return 0;
}