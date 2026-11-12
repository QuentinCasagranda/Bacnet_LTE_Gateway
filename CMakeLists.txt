cmake_minimum_required(VERSION 3.28.0)

#set(EXTRA_CONF_FILE ${CMAKE_CURRENT_SOURCE_DIR}/wifi.conf)
set(ZEPHYR_EXTRA_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/modules/gpios")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(test_wifi)

target_sources(app PRIVATE ./src/main.c ./src/wifi.c ./src/thread.c ./src/gpio.c ./src/Schedules_operations.c)


target_include_directories(app PUBLIC ./inc)