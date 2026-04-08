/*
 * Breathing LED for Arduino NANO 33 BLE using Zephyr
 * 
 * This application creates a breathing LED effect by gradually changing
 * the PWM duty cycle from 2% to 100% and back, with 50 levels total.
 * Each level change occurs every 10ms, resulting in a 1 Hz breathing frequency.
 * 
 * Hardware: Arduino NANO 33 BLE
 * LED: Built-in LED on GPIO P0.13 (or external LED on P0.24)
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/sys/printk.h>

/* PWM Configuration */
#define PWM_LED_NODE DT_ALIAS(pwm_led0)

#if !DT_NODE_HAS_STATUS(PWM_LED_NODE, okay)
#error "Unsupported board: pwm-led0 devicetree alias is not defined"
#endif

static const struct pwm_dt_spec pwm_led = PWM_DT_SPEC_GET(PWM_LED_NODE);

/* Breathing LED Parameters */
#define NUM_LEVELS          50      /* Number of duty cycle levels */
#define MIN_DUTY_PERCENT    2       /* Minimum duty cycle: 2% */
#define MAX_DUTY_PERCENT    100     /* Maximum duty cycle: 100% */
#define LEVEL_DELAY_MS      10      /* Delay between levels: 10ms */

/* PWM Period (frequency = 1kHz for smooth LED control) */
#define PWM_PERIOD_US       1000    /* 1ms period = 1kHz */

/**
 * @brief Calculate duty cycle in microseconds for a given percentage
 * 
 * @param percent Duty cycle percentage (0-100)
 * @return uint32_t Duty cycle in microseconds
 */
static uint32_t calculate_duty_us(uint8_t percent)
{
    return (PWM_PERIOD_US * percent) / 100;
}

/**
 * @brief Main application entry point
 */
int main(void)
{
    int ret;
    uint8_t current_level = 0;
    bool increasing = true;
    uint8_t duty_percent;
    uint32_t duty_us;

    printk("Arduino NANO 33 BLE - Breathing LED Demo\n");
    printk("Breathing frequency: 1 Hz\n");
    printk("Duty cycle levels: %d (from %d%% to %d%%)\n", 
           NUM_LEVELS, MIN_DUTY_PERCENT, MAX_DUTY_PERCENT);
    printk("Level change interval: %d ms\n\n", LEVEL_DELAY_MS);

    /* Check if PWM device is ready */
    if (!device_is_ready(pwm_led.dev)) {
        printk("Error: PWM device %s is not ready\n", pwm_led.dev->name);
        return -ENODEV;
    }

    printk("PWM device ready. Starting breathing effect...\n");

    /* Main breathing loop */
    while (1) {
        /* Calculate duty cycle percentage for current level
         * Map level (0-49) to duty cycle (2%-100%)
         * Formula: duty = MIN + (level * (MAX - MIN) / (NUM_LEVELS - 1))
         */
        duty_percent = MIN_DUTY_PERCENT + 
                      (current_level * (MAX_DUTY_PERCENT - MIN_DUTY_PERCENT)) / 
                      (NUM_LEVELS - 1);

        /* Convert percentage to microseconds */
        duty_us = calculate_duty_us(duty_percent);

        /* Set PWM duty cycle */
        ret = pwm_set_dt(&pwm_led, PWM_USEC(PWM_PERIOD_US), PWM_USEC(duty_us));
        if (ret < 0) {
            printk("Error: Failed to set PWM (err %d)\n", ret);
            return ret;
        }

        /* Debug output every 10 levels */
        if (current_level % 10 == 0) {
            printk("Level: %2d/%d, Duty: %3d%%, Direction: %s\n",
                   current_level + 1, NUM_LEVELS, duty_percent,
                   increasing ? "UP  " : "DOWN");
        }

        /* Wait for next level change */
        k_msleep(LEVEL_DELAY_MS);

        /* Update level and direction */
        if (increasing) {
            current_level++;
            if (current_level >= NUM_LEVELS) {
                current_level = NUM_LEVELS - 2;  /* Start decreasing from second-to-last */
                increasing = false;
            }
        } else {
            if (current_level == 0) {
                current_level = 1;  /* Start increasing from second level */
                increasing = true;
            } else {
                current_level--;
            }
        }
    }

    return 0;
}