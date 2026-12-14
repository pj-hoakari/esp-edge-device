idf_component_register(SRCS "mjpeg_main.c" "main.c" "camera.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_netif nvs_flash esp_http_server esp_http_client esp_peer usb_host_uvc esp_timer mbedtls esp_system esp_hw_support esp_app_format esp_driver_uart wpa_supplicant lwip esp_webcam_common
    EMBED_TXTFILES "web/mjpeg.html"
    WHOLE_ARCHIVE)
