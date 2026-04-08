/*
 * Ultrasonic Distance Sensor (HC-SR04) Application
 * Target: Arduino Nano 33 BLE with Zephyr RTOS
 * 
 * Measures distance using HC-SR04 ultrasonic sensor and prints to console
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get GPIO specs from device tree aliases */
static const struct gpio_dt_spec trig_pin = GPIO_DT_SPEC_GET(DT_ALIAS(sr04_trig), gpios);
static const struct gpio_dt_spec echo_pin = GPIO_DT_SPEC_GET(DT_ALIAS(sr04_echo), gpios);

/* Timing constants for HC-SR04 */
#define TRIG_PULSE_US           10      /* Trigger pulse width in microseconds */
#define MEASUREMENT_INTERVAL_MS 500     /* Measurement interval in milliseconds */
#define ECHO_TIMEOUT_US         30000   /* Echo timeout (30ms for ~5m max range) */

/* Speed of sound: 343 m/s at 20°C = 0.0343 cm/us
 * Distance = (echo_time_us * 0.0343) / 2
 * Simplified: distance_cm = echo_time_us / 58.0
 */
#define US_TO_CM_DIVISOR        58.0f

/* GPIO callback structure */
static struct gpio_callback echo_cb_data;
static volatile uint32_t echo_start_time = 0;
static volatile uint32_t echo_end_time = 0;
static volatile bool echo_received = false;

/**
 * @brief GPIO interrupt callback for echo pin
 */
void echo_pin_callback(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    int pin_state = gpio_pin_get_dt(&echo_pin);
    
    if (pin_state > 0) {
        /* Rising edge - echo pulse started */
        echo_start_time = k_cycle_get_32();
        echo_received = false;
    } else {
        /* Falling edge - echo pulse ended */
        echo_end_time = k_cycle_get_32();
        echo_received = true;
    }
}

/**
 * @brief Send trigger pulse to HC-SR04
 */
static void send_trigger_pulse(void)
{
    gpio_pin_set_dt(&trig_pin, 0);
    k_usleep(2);
    gpio_pin_set_dt(&trig_pin, 1);
    k_usleep(TRIG_PULSE_US);
    gpio_pin_set_dt(&trig_pin, 0);
}

/**
 * @brief Calculate distance from echo time
 * 
 * @param echo_time_us Echo pulse width in microseconds
 * @return Distance in centimeters
 */
static float calculate_distance(uint32_t echo_time_us)
{
    return (float)echo_time_us / US_TO_CM_DIVISOR;
}

/**
 * @brief Convert cycles to microseconds
 */
static uint32_t cycles_to_us(uint32_t cycles)
{
    return (uint32_t)k_cyc_to_us_floor32(cycles);
}

int main(void)
{
    int ret;
    
    printk("HC-SR04 Ultrasonic Distance Sensor\n");
    printk("===================================\n\n");
    
    /* Check if GPIO devices are ready */
    if (!device_is_ready(trig_pin.port)) {
        printk("Error: Trigger GPIO device not ready\n");
        return -1;
    }
    
    if (!device_is_ready(echo_pin.port)) {
        printk("Error: Echo GPIO device not ready\n");
        return -1;
    }
    
    /* Configure trigger pin as output */
    ret = gpio_pin_configure_dt(&trig_pin, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: Failed to configure trigger pin (%d)\n", ret);
        return ret;
    }
    
    /* Configure echo pin as input with interrupt on both edges */
    ret = gpio_pin_configure_dt(&echo_pin, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: Failed to configure echo pin (%d)\n", ret);
        return ret;
    }
    
    ret = gpio_pin_interrupt_configure_dt(&echo_pin, GPIO_INT_EDGE_BOTH);
    if (ret < 0) {
        printk("Error: Failed to configure echo pin interrupt (%d)\n", ret);
        return ret;
    }
    
    /* Setup GPIO callback */
    gpio_init_callback(&echo_cb_data, echo_pin_callback, BIT(echo_pin.pin));
    gpio_add_callback(echo_pin.port, &echo_cb_data);
    
    printk("Sensor initialized successfully\n");
    printk("Starting distance measurements...\n\n");
    
    /* Main measurement loop */
    while (1) {
        /* Reset flags */
        echo_received = false;
        echo_start_time = 0;
        echo_end_time = 0;
        
        /* Send trigger pulse */
        send_trigger_pulse();
        
        /* Wait for echo response with timeout */
        uint32_t timeout_start = k_uptime_get_32();
        while (!echo_received && (k_uptime_get_32() - timeout_start) < 100) {
            k_usleep(10);
        }
        
        if (echo_received && echo_end_time > echo_start_time) {
            /* Calculate echo pulse duration */
            uint32_t echo_cycles = echo_end_time - echo_start_time;
            uint32_t echo_time_us = cycles_to_us(echo_cycles);
            
            /* Check if measurement is valid (within sensor range) */
            if (echo_time_us > 0 && echo_time_us < ECHO_TIMEOUT_US) {
                float distance_cm = calculate_distance(echo_time_us);
                
                printk("Distance: %6.2f cm (%u us)\n", 
                       (double)distance_cm, echo_time_us);
            } else {
                printk("Out of range or invalid measurement\n");
            }
        } else {
            printk("No echo received (timeout)\n");
        }
        
        /* Wait before next measurement */
        k_msleep(MEASUREMENT_INTERVAL_MS);
    }
    
    return 0;
}