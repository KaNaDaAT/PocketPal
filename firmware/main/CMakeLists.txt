# WHOLE_ARCHIVE keeps hal.c and sync.c, whose functions only core calls.
idf_component_register(SRCS main.c hal.c board_input.c console.c audio.c sync.c
    REQUIRES core heap nvs_flash
    PRIV_REQUIRES esp_http_server esp_netif esp_wifi esp_event esp_app_format fatfs joltwallet__littlefs
                  espressif__button esp_driver_i2c esp_driver_usb_serial_jtag esp_timer
    EMBED_TXTFILES web/index.html
    WHOLE_ARCHIVE)
