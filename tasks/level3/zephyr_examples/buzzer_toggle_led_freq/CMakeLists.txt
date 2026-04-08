cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(nano33ble_button_timer_led_buzzer)
target_sources(app PRIVATE src/main.c)