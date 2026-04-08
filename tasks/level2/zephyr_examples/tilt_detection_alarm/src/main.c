/*
 * Arduino Nano 33 BLE - Tilt Alarm System
 * 
 * Monitors KY-020 tilt switch and sounds buzzer alarm on tilt detection
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>

/* Get GPIO specs from devicetree aliases */
static const struct gpio_dt_spec tilt_switch = GPIO_DT_SPEC_GET(DT_ALIAS(ky020), gpios);
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(DT_ALIAS(my_buzzer), gpios);

/* GPIO callback structure */
static struct gpio_callback tilt_cb_data;

/* Alarm control */
static volatile bool alarm_triggered = false;

/* Tilt switch interrupt handler */
static void tilt_switch_handler(const struct device *dev, 
                                struct gpio_callback *cb, 
                                uint32_t pins)
{
    /* Set flag to trigger alarm in main thread */
    alarm_triggered = true;
}

/* Sound alarm pattern */
static void sound_alarm(void)
{
    /* Beep pattern: 3 short beeps */
    for (int i = 0; i < 3; i++) {
        gpio_pin_set_dt(&buzzer, 1);  /* Turn buzzer ON */
        k_msleep(200);
        gpio_pin_set_dt(&buzzer, 0);  /* Turn buzzer OFF */
        k_msleep(100);
    }
}

int main(void)
{
    int ret;

    printk("Arduino Nano 33 BLE - Tilt Alarm System\n");

    /* Check if tilt switch device is ready */
    if (!gpio_is_ready_dt(&tilt_switch)) {
        printk("Error: tilt switch device %s is not ready\n", 
               tilt_switch.port->name);
        return -1;
    }

    /* Check if buzzer device is ready */
    if (!gpio_is_ready_dt(&buzzer)) {
        printk("Error: buzzer device %s is not ready\n", 
               buzzer.port->name);
        return -1;
    }

    /* Configure tilt switch as input with pull-up */
    ret = gpio_pin_configure_dt(&tilt_switch, GPIO_INPUT);
    if (ret < 0) {
        printk("Error: failed to configure tilt switch pin %d\n", ret);
        return ret;
    }

    /* Configure buzzer as output, initially OFF */
    ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Error: failed to configure buzzer pin %d\n", ret);
        return ret;
    }

    /* Configure interrupt on tilt switch - trigger on both edges */
    ret = gpio_pin_interrupt_configure_dt(&tilt_switch, 
                                          GPIO_INT_EDGE_BOTH);
    if (ret < 0) {
        printk("Error: failed to configure interrupt %d\n", ret);
        return ret;
    }

    /* Initialize and add callback for tilt switch */
    gpio_init_callback(&tilt_cb_data, tilt_switch_handler, 
                       BIT(tilt_switch.pin));
    gpio_add_callback(tilt_switch.port, &tilt_cb_data);

    printk("Tilt alarm system initialized\n");
    printk("Monitoring tilt switch...\n");

    /* Main loop */
    while (1) {
        /* Check if alarm was triggered */
        if (alarm_triggered) {
            alarm_triggered = false;
            
            /* Read current tilt switch state */
            int state = gpio_pin_get_dt(&tilt_switch);
            
            printk("Tilt detected! Switch state: %s\n", 
                   state ? "CLOSED" : "OPEN");
            
            /* Sound the alarm */
            sound_alarm();
        }
        
        /* Sleep to reduce CPU usage */
        k_msleep(10);
    }

    return 0;
}