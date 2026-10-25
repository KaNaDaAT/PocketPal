# WHOLE_ARCHIVE keeps hal.c, whose functions only core calls.
idf_component_register(SRCS main.c hal.c board_input.c console.c REQUIRES core heap nvs_flash PRIV_REQUIRES esp_http_server esp_netif joltwallet__littlefs espressif__button esp_driver_i2c esp_driver_usb_serial_jtag esp_timer WHOLE_ARCHIVE)
