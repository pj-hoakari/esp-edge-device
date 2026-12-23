idf_component_register(SRCS "stamps3_main.c" "camera_ov3660.c" "burst.c" "burst_sender.c" "diag.c" "local_signaling.c"
    "status_led.c" "status_led_state.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_netif nvs_flash esp_http_client esp_http_server esp_peer esp_timer mbedtls esp_system
        esp_hw_support esp_app_format esp_driver_uart esp_driver_usb_serial_jtag esp_driver_gpio esp_driver_i2c
        wpa_supplicant lwip esp_mm esp_hal_pmu soc hal espressif__cjson espressif__esp32-camera
        esp_webcam_common
    WHOLE_ARCHIVE)
