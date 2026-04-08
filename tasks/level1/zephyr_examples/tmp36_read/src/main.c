#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/usb/usb_device.h>
#include <zephyr/sys/printk.h>

/* 1. Get the ADC channel spec from the zephyr,user node */
static const struct adc_dt_spec tmp36_channel = ADC_DT_SPEC_GET(DT_PATH(zephyr_user));

int main(void)
{
    int err;
    int16_t sample_buffer;
    int32_t mv_value;

    printk("first");

    
    /* Give the host PC a moment to enumerate the USB serial port */
    k_sleep(K_SECONDS(2));

    /* 3. Check readiness and configure the ADC channel */
    if (!adc_is_ready_dt(&tmp36_channel)) {
        printk("Error: ADC controller is not ready\n");
        return -1;
    }

    err = adc_channel_setup_dt(&tmp36_channel);
    if (err < 0) {
        printk("Error: Could not setup ADC channel (err %d)\n", err);
        return -1;
    }

    /* 4. Prepare the sequence structure for reading */
    struct adc_sequence sequence = {
        .buffer = &sample_buffer,
        .buffer_size = sizeof(sample_buffer),
    };
    
    /* This helper automatically fills in the resolution and channel bitmask from your DT */
    adc_sequence_init_dt(&tmp36_channel, &sequence);

    printk("Starting TMP36 Temperature Readings...\n");

    while (1) {
        /* 5. Read the raw ADC value into sample_buffer */
        err = adc_read_dt(&tmp36_channel, &sequence);
        if (err < 0) {
            printk("ADC read failed (err %d)\n", err);
            k_sleep(K_SECONDS(1));
            continue;
        }

        /* 6. Convert the raw value to millivolts */
        mv_value = sample_buffer;
        err = adc_raw_to_millivolts_dt(&tmp36_channel, &mv_value);
        
        if (err < 0) {
            printk("Error: Conversion to millivolts failed\n");
        } else {
            /* * 7. TMP36 Math: 
             * The sensor outputs 500 mV at 0 C, with a scale factor of 10 mV per C.
             */
            int32_t temp_c = (mv_value - 500) / 10;
            
            printk("Raw: %d | Voltage: %d mV | Temp: %d C\n", 
                   sample_buffer, mv_value, temp_c);
        }

        k_sleep(K_SECONDS(1));
    }
    
    return 0;
}