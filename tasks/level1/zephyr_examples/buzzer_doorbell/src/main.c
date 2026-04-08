#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

/* Get button and buzzer from device tree aliases */
#define BUTTON_NODE DT_ALIAS(my_button)
#define BUZZER_NODE DT_ALIAS(my_buzzer)

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(BUTTON_NODE, gpios);
static const struct gpio_dt_spec buzzer = GPIO_DT_SPEC_GET(BUZZER_NODE, gpios);

/* Debouncing parameters */
#define DEBOUNCE_DELAY_MS 50

static struct gpio_callback button_cb_data;
static struct k_work_delayable button_work;

/* Work handler for debounced button processing */
void button_work_handler(struct k_work *work)
{
	int button_state = gpio_pin_get_dt(&button);
	
	if (button_state < 0) {
		printk("Error reading button state\n");
		return;
	}

	/* Button pressed (active low with pull-up) */
	if (button_state == 1) {
		gpio_pin_set_dt(&buzzer, 1);
		printk("Button pressed - Buzzer ON\n");
	} else {
		gpio_pin_set_dt(&buzzer, 0);
		printk("Button released - Buzzer OFF\n");
	}
}

/* Button interrupt handler */
void button_pressed_isr(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	/* Schedule debounced work */
	k_work_reschedule(&button_work, K_MSEC(DEBOUNCE_DELAY_MS));
    printk("press\n");
}

int main(void)
{
	int ret;

	printk("Arduino Nano 33 BLE - Button Buzzer Control\n");

	/* Initialize debounce work */
	k_work_init_delayable(&button_work, button_work_handler);

	/* Configure buzzer as output */
	if (!gpio_is_ready_dt(&buzzer)) {
		printk("Error: Buzzer device not ready\n");
		return -1;
	}

	ret = gpio_pin_configure_dt(&buzzer, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		printk("Error configuring buzzer pin: %d\n", ret);
		return -1;
	}

	/* Configure button as input */
	if (!gpio_is_ready_dt(&button)) {
		printk("Error: Button device not ready\n");
		return -1;
	}

	ret = gpio_pin_configure_dt(&button, GPIO_INPUT);
	if (ret < 0) {
		printk("Error configuring button pin: %d\n", ret);
		return -1;
	}

	/* Configure button interrupt on both edges */
	ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_BOTH);
	if (ret < 0) {
		printk("Error configuring button interrupt: %d\n", ret);
		return -1;
	}

	/* Initialize and add button callback */
	gpio_init_callback(&button_cb_data, button_pressed_isr, BIT(button.pin));
	ret = gpio_add_callback(button.port, &button_cb_data);
	if (ret < 0) {
		printk("Error adding button callback: %d\n", ret);
		return -1;
	}

	printk("System initialized successfully\n");
	printk("Press button to activate buzzer\n");

	/* Main loop - system runs on interrupts */
	while (1) {
		k_sleep(K_FOREVER);
	}

	return 0;
}