# PhoneDesk Clicker: an ESP32-S3 that drives one iPhone as a wired USB mouse (AssistiveTouch), controlled from
# the PhoneDesk website. Built from Espressif's esp-iot-solution examples/usb/device/usb_hid_device.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(phonedesk_clicker)
