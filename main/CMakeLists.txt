idf_component_register(
    SRCS "main.c" "mouse.c" "config.c" "wifi.c" "portal.c" "link.c" "board_id.c" "ble_setup.c" "ota.c"
    INCLUDE_DIRS "."
    REQUIRES usb nvs_flash esp_wifi esp_netif esp_event esp_http_server esp_http_client esp-tls json driver esp_timer app_update esp_https_ota
)

# Same wiring as Espressif's usb_hid_device example: give TinyUSB our tusb_config.h and descriptors.
idf_build_get_property(build_components BUILD_COMPONENTS)
if(tinyusb IN_LIST build_components)
    set(tinyusb_name tinyusb)
else()
    set(tinyusb_name espressif__tinyusb)
endif()
idf_component_get_property(tusb_lib ${tinyusb_name} COMPONENT_LIB)
target_include_directories(${tusb_lib} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_sources(${tusb_lib} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/usb_descriptors.c")
cmake_policy(SET CMP0079 NEW)
