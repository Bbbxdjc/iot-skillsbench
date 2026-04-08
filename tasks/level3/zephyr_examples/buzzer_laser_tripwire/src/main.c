/*
 * Laser Tripwire Alarm System
 * Board: Arduino Nano 33 BLE (nRF52840)
 * Framework: Zephyr RTOS
 * 
 * Description:
 * - Laser emitter continuously illuminates photoresistor
 * - When beam is blocked, photoresistor resistance increases (voltage drops)
 * - System triggers buzzer alarm when beam interruption detected
 * - Uses ADC to read photoresistor voltage level
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/sys/printk.h>

/* Device tree aliases */
#define BUZZER_NODE     DT_ALIAS(my_buzzer)
#define EMITTER_NODE    DT_ALIAS(emitter)
#define LOCK_RELAY_NODE DT_ALIAS(lock_relay)

/* ADC configuration for photoresistor */
#define ADC_NODE        DT_NODELABEL(adc)
#define ADC_RESOLUTION  12
#define ADC_GAIN        ADC_GAIN_1_6
#define ADC_REFERENCE   ADC_REF_INTERNAL
#define ADC_ACQUISITION_TIME ADC_ACQ_TIME_DEFAULT
#define ADC_CHANNEL     0  /* AIN0 - P0.04 on nRF52840 */

/* Threshold and timing constants */
#define LIGHT_THRESHOLD     2000  /* ADC value below this = beam blocked */
#define DEBOUNCE_DELAY_MS   100   /* Debounce time for stable reading */
#define SAMPLE_INTERVAL_MS  50    /* ADC sampling interval */
#define ALARM_DURATION_MS   2000  /* How long buzzer sounds */

/* GPIO device tree specs */
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(BUZZER_NODE, gpios);
static const struct gpio_dt_spec emitter = GPIO_DT_SPEC_GET(EMITTER_NODE, gpios);
static const struct gpio_dt_spec lock_relay = GPIO_DT_SPEC_GET(LOCK_RELAY_NODE, gpios);

/* ADC configuration */
static const struct device *adc_dev = DEVICE_DT_GET(ADC_NODE);
static struct adc_channel_cfg channel_cfg = {
    .gain = ADC_GAIN,
    .reference = ADC_REFERENCE,
    .acquisition_time = ADC_ACQUISITION_TIME,
    .channel_id = ADC_CHANNEL,
    .differential = 0
};

static int16_t adc_sample_buffer;
static struct adc_sequence sequence = {
    .buffer = &adc_sample_buffer,
    .buffer_size = sizeof(adc_sample_buffer),
    .resolution = ADC_RESOLUTION,
};

/* State tracking */
static bool alarm_active = false;
static bool beam_blocked = false;
static uint32_t last_trigger_time = 0;

/**
 * Initialize ADC for photoresistor reading
 */
static int setup_adc(void)
{
    int ret;

    if (!device_is_ready(adc_dev)) {
        printk("ADC device not ready\n");
        return -ENODEV;
    }

    /* Configure ADC channel */
    ret = adc_channel_setup(adc_dev, &channel_cfg);
    if (ret < 0) {
        printk("ADC channel setup failed: %d\n", ret);
        return ret;
    }

    /* Setup ADC sequence */
    ret = adc_sequence_init_dt(adc_dev, &sequence);
    if (ret < 0) {
        printk("ADC sequence init failed: %d\n", ret);
        return ret;
    }

    sequence.channels = BIT(ADC_CHANNEL);

    printk("ADC initialized successfully\n");
    return 0;
}

/**
 * Read photoresistor ADC value
 */
static int read_photoresistor(void)
{
    int ret;

    ret = adc_read(adc_dev, &sequence);
    if (ret < 0) {
        printk("ADC read failed: %d\n", ret);
        return -1;
    }

    /* Convert to millivolts if needed for debugging */
    int32_t val_mv = adc_sample_buffer;
    adc_raw_to_millivolts_dt(adc_dev, &val_mv);

    return adc_sample_buffer;
}

/**
 * Activate alarm (buzzer and lock relay)
 */
static void activate_alarm(void)
{
    if (!alarm_active) {
        printk("ALARM! Laser beam blocked!\n");
        gpio_pin_set_dt(&buzzer, 1);
        gpio_pin_set_dt(&lock_relay, 1);
        alarm_active = true;
        last_trigger_time = k_uptime_get_32();
    }
}

/**
 * Deactivate alarm
 */
static void deactivate_alarm(void)
{
    if (alarm_active) {
        printk("Alarm deactivated - beam restored\n");
        gpio_pin_set_dt(&buzzer, 0);
        gpio_pin_set_dt(&lock_relay, 0);
        alarm_active = false;
    }
}

/**
 * Check if beam is blocked with debouncing
 */
static bool is_beam_blocked_debounced(int light_level)
{
    static int low_count = 0;
    static int high_count = 0;
    static bool last_state = false;

    if (light_level < LIGHT_THRESHOLD) {
        low_count++;
        high_count = 0;

        if (low_count >= 3 && !last_state) {
            last_state = true;
            return true;
        }
    } else {
        high_count++;
        low_count = 0;

        if (high_count >= 3 && last_state) {
            last_state = false;
        }
    }

    return last_state;
}

/**
 * Main application entry point
 */
int main(void)
{
    int ret;

    printk("Laser Tripwire Alarm System\n");
    printk("Board: Arduino Nano 33 BLE\n");
    printk("Framework: Zephyr RTOS\n\n");

    /* Initialize buzzer GPIO */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Buzzer GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Failed to configure buzzer GPIO: %d\n", ret);
        return ret;
    }

    /* Initialize laser emitter GPIO */
    if (!gpio_is_ready_dt(&emitter)) {
        printk("Emitter GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&emitter, GPIO_OUTPUT_ACTIVE);
    if (ret < 0) {
        printk("Failed to configure emitter GPIO: %d\n", ret);
        return ret;
    }

    /* Initialize lock relay GPIO */
    if (!gpio_is_ready_dt(&lock_relay)) {
        printk("Lock relay GPIO device not ready\n");
        return -1;
    }
    ret = gpio_pin_configure_dt(&lock_relay, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Failed to configure lock relay GPIO: %d\n", ret);
        return ret;
    }

    /* Initialize ADC */
    ret = setup_adc();
    if (ret < 0) {
        printk("ADC setup failed\n");
        return ret;
    }

    /* Turn on laser emitter */
    gpio_pin_set_dt(&emitter, 1);
    printk("Laser emitter activated\n");

    /* Wait for system to stabilize */
    k_sleep(K_MSEC(500));

    printk("System armed - monitoring laser beam\n\n");

    /* Main monitoring loop */
    while (1) {
        /* Read photoresistor light level */
        int light_level = read_photoresistor();

        if (light_level < 0) {
            printk("ADC read error\n");
            k_sleep(K_MSEC(SAMPLE_INTERVAL_MS));
            continue;
        }

        /* Check if beam is blocked with debouncing */
        beam_blocked = is_beam_blocked_debounced(light_level);

        /* Print status periodically */
        static uint32_t last_print = 0;
        if (k_uptime_get_32() - last_print > 1000) {
            printk("Light level: %d | Beam: %s | Alarm: %s\n",
                   light_level,
                   beam_blocked ? "BLOCKED" : "OK",
                   alarm_active ? "ACTIVE" : "OFF");
            last_print = k_uptime_get_32();
        }

        /* Handle alarm state */
        if (beam_blocked) {
            activate_alarm();
        } else {
            /* Auto-reset alarm after duration if beam restored */
            if (alarm_active && 
                (k_uptime_get_32() - last_trigger_time > ALARM_DURATION_MS)) {
                deactivate_alarm();
            }
        }

        /* Sample at regular intervals */
        k_sleep(K_MSEC(SAMPLE_INTERVAL_MS));
    }

    return 0;
}