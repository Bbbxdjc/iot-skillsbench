/*
 * Copyright (c) 2024
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/sys/printk.h>

/* LED configuration from devicetree alias */
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(my_led), gpios);

/* ADC configuration from devicetree */
static const struct adc_dt_spec adc_channel = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);

/* Light threshold in millivolts - adjust based on your photoresistor circuit */
#define LIGHT_THRESHOLD_MV 1500

/* Sample buffer for ADC */
static int16_t sample_buffer;

/* ADC sequence structure */
static struct adc_sequence sequence = {
	.buffer = &sample_buffer,
	.buffer_size = sizeof(sample_buffer),
};

int main(void)
{
	int ret;
	int32_t mv_value;

	printk("Arduino Nano 33 BLE - Light Sensor Application\n");

	/* Check if LED device is ready */
	if (!gpio_is_ready_dt(&led)) {
		printk("Error: LED device %s is not ready\n", led.port->name);
		return -1;
	}

	/* Configure LED GPIO pin as output */
	ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		printk("Error: failed to configure LED pin %d\n", ret);
		return ret;
	}

	/* Check if ADC device is ready */
	if (!adc_is_ready_dt(&adc_channel)) {
		printk("Error: ADC device is not ready\n");
		return -1;
	}

	/* Setup ADC channel */
	ret = adc_channel_setup_dt(&adc_channel);
	if (ret < 0) {
		printk("Error: failed to setup ADC channel %d\n", ret);
		return ret;
	}

	/* Initialize ADC sequence */
	ret = adc_sequence_init_dt(&adc_channel, &sequence);
	if (ret < 0) {
		printk("Error: failed to initialize ADC sequence %d\n", ret);
		return ret;
	}

	printk("Light sensor monitoring started\n");
	printk("Threshold: %d mV\n", LIGHT_THRESHOLD_MV);

	while (1) {
		/* Read ADC value */
		ret = adc_read_dt(&adc_channel, &sequence);
		if (ret < 0) {
			printk("Error: ADC read failed %d\n", ret);
			k_sleep(K_MSEC(1000));
			continue;
		}

		/* Convert raw ADC value to millivolts */
		mv_value = sample_buffer;
		ret = adc_raw_to_millivolts_dt(&adc_channel, &mv_value);
		if (ret < 0) {
			printk("Error: conversion to mV failed %d\n", ret);
			k_sleep(K_MSEC(1000));
			continue;
		}

		printk("Light level: %d mV\n", mv_value);

		/* Check if light level is below threshold */
		if (mv_value < LIGHT_THRESHOLD_MV) {
			/* Low light detected - turn LED ON */
			gpio_pin_set_dt(&led, 1);
			printk("Low light detected - LED ON\n");
		} else {
			/* Sufficient light - turn LED OFF */
			gpio_pin_set_dt(&led, 0);
			printk("Sufficient light - LED OFF\n");
		}

		/* Wait before next reading */
		k_sleep(K_MSEC(500));
	}

	return 0;
}