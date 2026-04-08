/*
 * DS1307 RTC Module with Arduino Nano 33 BLE (nRF52840) - Zephyr RTOS
 * 
 * This application:
 * 1. Initializes I2C communication with DS1307 RTC
 * 2. Sets the time to 2026/02/02 15:37:00
 * 3. Continuously reads and prints the current time/date to serial console
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>

/* DS1307 I2C Address */
#define DS1307_ADDR         0x68

/* DS1307 Register Addresses */
#define DS1307_REG_SECOND   0x00
#define DS1307_REG_MINUTE   0x01
#define DS1307_REG_HOUR     0x02
#define DS1307_REG_DAY      0x03
#define DS1307_REG_DATE     0x04
#define DS1307_REG_MONTH    0x05
#define DS1307_REG_YEAR     0x06
#define DS1307_REG_CONTROL  0x07

/* Get I2C device from device tree */
#define I2C0_NODE DT_NODELABEL(i2c0)

/* RTC Time Structure */
typedef struct {
    uint8_t second;
    uint8_t minute;
    uint8_t hour;
    uint8_t day;        /* Day of week (1-7) */
    uint8_t date;       /* Day of month (1-31) */
    uint8_t month;      /* Month (1-12) */
    uint8_t year;       /* Year (00-99) */
} rtc_time_t;

/* Convert decimal to BCD */
static uint8_t dec_to_bcd(uint8_t dec)
{
    return ((dec / 10) << 4) | (dec % 10);
}

/* Convert BCD to decimal */
static uint8_t bcd_to_dec(uint8_t bcd)
{
    return ((bcd >> 4) * 10) + (bcd & 0x0F);
}

/* Write data to DS1307 register */
static int ds1307_write_reg(const struct device *i2c_dev, uint8_t reg_addr, uint8_t value)
{
    uint8_t data[2] = {reg_addr, value};
    
    return i2c_write(i2c_dev, data, sizeof(data), DS1307_ADDR);
}

/* Read data from DS1307 register */
static int ds1307_read_reg(const struct device *i2c_dev, uint8_t reg_addr, uint8_t *value)
{
    int ret;
    
    ret = i2c_write(i2c_dev, &reg_addr, 1, DS1307_ADDR);
    if (ret < 0) {
        return ret;
    }
    
    return i2c_read(i2c_dev, value, 1, DS1307_ADDR);
}

/* Set time on DS1307 */
static int ds1307_set_time(const struct device *i2c_dev, const rtc_time_t *time)
{
    uint8_t data[8];
    int ret;
    
    /* Prepare data buffer with register address and time data */
    data[0] = DS1307_REG_SECOND;
    data[1] = dec_to_bcd(time->second) & 0x7F;  /* Clear CH bit */
    data[2] = dec_to_bcd(time->minute);
    data[3] = dec_to_bcd(time->hour) & 0x3F;    /* 24-hour format */
    data[4] = dec_to_bcd(time->day);
    data[5] = dec_to_bcd(time->date);
    data[6] = dec_to_bcd(time->month);
    data[7] = dec_to_bcd(time->year);
    
    /* Write all time registers in one transaction */
    ret = i2c_write(i2c_dev, data, sizeof(data), DS1307_ADDR);
    if (ret < 0) {
        printk("Error: Failed to set time on DS1307 (error %d)\n", ret);
        return ret;
    }
    
    printk("Time set successfully: 20%02d/%02d/%02d %02d:%02d:%02d\n",
           time->year, time->month, time->date,
           time->hour, time->minute, time->second);
    
    return 0;
}

/* Get time from DS1307 */
static int ds1307_get_time(const struct device *i2c_dev, rtc_time_t *time)
{
    uint8_t data[7];
    uint8_t reg_addr = DS1307_REG_SECOND;
    int ret;
    
    /* Write register address */
    ret = i2c_write(i2c_dev, &reg_addr, 1, DS1307_ADDR);
    if (ret < 0) {
        return ret;
    }
    
    /* Read all time registers */
    ret = i2c_read(i2c_dev, data, sizeof(data), DS1307_ADDR);
    if (ret < 0) {
        return ret;
    }
    
    /* Parse BCD data */
    time->second = bcd_to_dec(data[0] & 0x7F);
    time->minute = bcd_to_dec(data[1] & 0x7F);
    time->hour = bcd_to_dec(data[2] & 0x3F);
    time->day = bcd_to_dec(data[3] & 0x07);
    time->date = bcd_to_dec(data[4] & 0x3F);
    time->month = bcd_to_dec(data[5] & 0x1F);
    time->year = bcd_to_dec(data[6]);
    
    return 0;
}

/* Initialize DS1307 */
static int ds1307_init(const struct device *i2c_dev)
{
    uint8_t ch_bit;
    int ret;
    
    /* Read seconds register to check CH (Clock Halt) bit */
    ret = ds1307_read_reg(i2c_dev, DS1307_REG_SECOND, &ch_bit);
    if (ret < 0) {
        printk("Error: Failed to communicate with DS1307 (error %d)\n", ret);
        return ret;
    }
    
    /* If CH bit is set, clear it to start the oscillator */
    if (ch_bit & 0x80) {
        printk("DS1307 clock was halted, starting oscillator...\n");
        ret = ds1307_write_reg(i2c_dev, DS1307_REG_SECOND, ch_bit & 0x7F);
        if (ret < 0) {
            return ret;
        }
    }
    
    /* Enable square wave output at 1Hz (optional) */
    ret = ds1307_write_reg(i2c_dev, DS1307_REG_CONTROL, 0x10);
    if (ret < 0) {
        return ret;
    }
    
    printk("DS1307 RTC initialized successfully\n");
    return 0;
}

/* Get day of week name */
static const char* get_day_name(uint8_t day)
{
    const char *days[] = {"", "Sunday", "Monday", "Tuesday", "Wednesday", 
                          "Thursday", "Friday", "Saturday"};
    
    if (day >= 1 && day <= 7) {
        return days[day];
    }
    return "Unknown";
}

int main(void)
{
    const struct device *i2c_dev;
    rtc_time_t current_time;
    int ret;
    
    printk("\n=== DS1307 RTC Module - Arduino Nano 33 BLE ===\n");
    printk("Zephyr RTOS - I2C Communication\n\n");
    
    /* Get I2C device */
    i2c_dev = DEVICE_DT_GET(I2C0_NODE);
    if (!device_is_ready(i2c_dev)) {
        printk("Error: I2C device not ready\n");
        return -1;
    }
    
    printk("I2C device ready\n");
    
    /* Initialize DS1307 */
    ret = ds1307_init(i2c_dev);
    if (ret < 0) {
        printk("Error: DS1307 initialization failed\n");
        return -1;
    }
    
    /* Set initial time: 2026/02/02 15:37:00 (Monday) */
    rtc_time_t set_time = {
        .second = 0,
        .minute = 37,
        .hour = 15,
        .day = 2,       /* Monday */
        .date = 2,
        .month = 2,
        .year = 26      /* 2026 */
    };
    
    printk("\nSetting time to: 2026/02/02 (Monday) 15:37:00\n");
    ret = ds1307_set_time(i2c_dev, &set_time);
    if (ret < 0) {
        printk("Error: Failed to set time\n");
        return -1;
    }
    
    /* Wait a moment for the RTC to stabilize */
    k_sleep(K_MSEC(100));
    
    printk("\n=== Reading time from DS1307 RTC ===\n\n");
    
    /* Main loop: Read and display time every second */
    while (1) {
        ret = ds1307_get_time(i2c_dev, &current_time);
        if (ret < 0) {
            printk("Error: Failed to read time from DS1307 (error %d)\n", ret);
        } else {
            /* Print date and time */
            printk("Date: 20%02d/%02d/%02d (%s) | Time: %02d:%02d:%02d\n",
                   current_time.year, current_time.month, current_time.date,
                   get_day_name(current_time.day),
                   current_time.hour, current_time.minute, current_time.second);
        }
        
        /* Wait 1 second before next reading */
        k_sleep(K_MSEC(1000));
    }
    
    return 0;
}