cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(arduino_nano_33_ble_mpu6050_lcd_averaging)
target_sources(app PRIVATE src/main.c)