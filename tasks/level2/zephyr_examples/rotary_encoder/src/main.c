/*
 * Copyright (c) 2024
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get GPIO specs from devicetree aliases */
static const struct gpio_dt_spec encoder_clk = GPIO_DT_SPEC_GET(DT_ALIAS(encoder_clk), gpios);
static const struct gpio_dt_spec encoder_dt = GPIO_DT_SPEC_GET(DT_ALIAS(encoder_dt), gpios);

/* Encoder state variables */
static volatile int32_t encoder_position = 0;
static volatile uint8_t last_clk_state = 0;
static volatile int8_t last_direction = 0; /* -1 = CCW, 0 = none, 1 = CW */

/* GPIO callback structures */
static struct gpio_callback encoder_clk_cb_data;

/* Encoder interrupt callback */
static void encoder_clk_callback(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	int clk_state = gpio_pin_get_dt(&encoder_clk);
	int dt_state = gpio_pin_get_dt(&encoder_dt);

	/* Determine rotation direction based on CLK and DT states */
	if (clk_state != last_clk_state) {
		if (clk_state == 1) { /* Rising edge on CLK */
			if (dt_state == 0) {
				/* Clockwise rotation */
				encoder_position++;
				last_direction = 1;
			} else {
				/* Counter-clockwise rotation */
				encoder_position--;
				last_direction = -1;
			}
		}
		last_clk_state = clk_state;
	}
}

int main(void)
{
	int ret;

	printk("Rotary Encoder Position Tracker\n");
	printk("================================\n\n");

	/* Check if GPIO devices are ready */
	if (!gpio_is_ready_dt(&encoder_clk)) {
		printk("Error: encoder-clk GPIO device not ready\n");
		return -1;
	}

	if (!gpio_is_ready_dt(&encoder_dt)) {
		printk("Error: encoder-dt GPIO device not ready\n");
		return -1;
	}

	/* Configure CLK pin as input */
	ret = gpio_pin_configure_dt(&encoder_clk, GPIO_INPUT);
	if (ret < 0) {
		printk("Error: failed to configure encoder-clk pin (%d)\n", ret);
		return ret;
	}

	/* Configure DT pin as input */
	ret = gpio_pin_configure_dt(&encoder_dt, GPIO_INPUT);
	if (ret < 0) {
		printk("Error: failed to configure encoder-dt pin (%d)\n", ret);
		return ret;
	}

	/* Configure interrupt on CLK pin for both edges */
	ret = gpio_pin_interrupt_configure_dt(&encoder_clk, GPIO_INT_EDGE_BOTH);
	if (ret < 0) {
		printk("Error: failed to configure interrupt on encoder-clk (%d)\n", ret);
		return ret;
	}

	/* Initialize and add callback for CLK pin */
	gpio_init_callback(&encoder_clk_cb_data, encoder_clk_callback, BIT(encoder_clk.pin));
	ret = gpio_add_callback(encoder_clk.port, &encoder_clk_cb_data);
	if (ret < 0) {
		printk("Error: failed to add callback (%d)\n", ret);
		return ret;
	}

	/* Read initial state */
	last_clk_state = gpio_pin_get_dt(&encoder_clk);

	printk("Rotary encoder initialized successfully\n");
	printk("Rotate the encoder to see position changes\n\n");

	/* Main loop - print position and direction periodically */
	int32_t last_printed_position = 0;
	int8_t last_printed_direction = 0;

	while (1) {
		/* Only print when position or direction changes */
		if (encoder_position != last_printed_position || 
		    last_direction != last_printed_direction) {
			
			const char *direction_str;
			if (last_direction == 1) {
				direction_str = "Clockwise (CW)";
			} else if (last_direction == -1) {
				direction_str = "Counter-Clockwise (CCW)";
			} else {
				direction_str = "None";
			}

			printk("Position: %5d | Direction: %s\n", 
			       encoder_position, direction_str);

			last_printed_position = encoder_position;
			last_printed_direction = last_direction;
		}

		k_msleep(50); /* Update rate: 20Hz */
	}

	return 0;
}