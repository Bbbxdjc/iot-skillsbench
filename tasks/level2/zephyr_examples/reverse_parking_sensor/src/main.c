#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get device tree aliases */
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(my_led), gpios);
static const struct gpio_dt_spec trig = GPIO_DT_SPEC_GET(DT_ALIAS(sr04_trig), gpios);
static const struct gpio_dt_spec echo = GPIO_DT_SPEC_GET(DT_ALIAS(sr04_echo), gpios);
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(DT_ALIAS(my_buzzer), gpios);

/* Distance thresholds in cm */
#define MAX_DISTANCE 400
#define MIN_DISTANCE 2

/* Frequency range in Hz */
#define MIN_FREQ 1
#define MAX_FREQ 20

/* Timeout for echo pulse in microseconds */
#define ECHO_TIMEOUT_US 30000

/* Function to measure distance using HC-SR04 */
static int32_t measure_distance(void)
{
    uint32_t start_time, end_time, pulse_duration;
    int32_t distance;
    int ret;

    /* Send 10us trigger pulse */
    gpio_pin_set_dt(&trig, 1);
    k_busy_wait(10);
    gpio_pin_set_dt(&trig, 0);

    /* Wait for echo pin to go high */
    uint32_t timeout = k_uptime_get_32() + 100; /* 100ms timeout */
    while (gpio_pin_get_dt(&echo) == 0) {
        if (k_uptime_get_32() > timeout) {
            return -1;
        }
    }

    start_time = k_cycle_get_32();

    /* Wait for echo pin to go low */
    timeout = k_uptime_get_32() + 100;
    while (gpio_pin_get_dt(&echo) == 1) {
        if (k_uptime_get_32() > timeout) {
            return -1;
        }
    }

    end_time = k_cycle_get_32();

    /* Calculate pulse duration in microseconds */
    pulse_duration = k_cyc_to_us_near32(end_time - start_time);

    /* Calculate distance in cm (speed of sound = 343 m/s) */
    /* Distance = (pulse_duration * 0.0343) / 2 */
    distance = (pulse_duration * 343) / (2 * 10000);

    if (distance < MIN_DISTANCE || distance > MAX_DISTANCE) {
        return -1;
    }

    return distance;
}

/* Function to map distance to frequency */
static uint32_t distance_to_frequency(int32_t distance)
{
    uint32_t freq;

    /* Clamp distance to valid range */
    if (distance < MIN_DISTANCE) {
        distance = MIN_DISTANCE;
    }
    if (distance > MAX_DISTANCE) {
        distance = MAX_DISTANCE;
    }

    /* Map distance inversely to frequency (closer = higher frequency) */
    freq = MAX_FREQ - ((distance - MIN_DISTANCE) * (MAX_FREQ - MIN_FREQ)) / (MAX_DISTANCE - MIN_DISTANCE);

    if (freq < MIN_FREQ) {
        freq = MIN_FREQ;
    }
    if (freq > MAX_FREQ) {
        freq = MAX_FREQ;
    }

    return freq;
}

int main(void)
{
    int ret;
    int32_t distance;
    uint32_t frequency;
    uint32_t period_ms;
    bool led_state = false;

    printk("HC-SR04 Ultrasonic Sensor with LED and Buzzer\n");

    /* Configure LED */
    if (!gpio_is_ready_dt(&led)) {
        printk("LED GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Failed to configure LED pin\n");
        return -1;
    }

    /* Configure Trigger pin */
    if (!gpio_is_ready_dt(&trig)) {
        printk("Trigger GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&trig, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Failed to configure trigger pin\n");
        return -1;
    }

    /* Configure Echo pin */
    if (!gpio_is_ready_dt(&echo)) {
        printk("Echo GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&echo, GPIO_INPUT);
    if (ret < 0) {
        printk("Failed to configure echo pin\n");
        return -1;
    }

    /* Configure Buzzer */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Buzzer GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Failed to configure buzzer pin\n");
        return -1;
    }

    printk("System initialized successfully\n");

    while (1) {
        /* Measure distance */
        distance = measure_distance();

        if (distance > 0) {
            /* Convert distance to frequency */
            frequency = distance_to_frequency(distance);
            period_ms = 1000 / (2 * frequency); /* Half period for toggle */

            printk("Distance: %d cm, Frequency: %d Hz\n", distance, frequency);

            /* Toggle LED and buzzer */
            led_state = !led_state;
            gpio_pin_set_dt(&led, led_state);
            gpio_pin_set_dt(&buzzer, led_state);

            k_msleep(period_ms);
        } else {
            printk("Invalid distance reading\n");
            /* Turn off LED and buzzer on error */
            gpio_pin_set_dt(&led, 0);
            gpio_pin_set_dt(&buzzer, 0);
            k_msleep(100);
        }
    }

    return 0;
}