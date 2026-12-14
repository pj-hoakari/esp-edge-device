set(WEBCAM_MAIN "${CMAKE_CURRENT_LIST_DIR}/../../esp_webcam/main")
idf_component_register(SRCS "stamps3_main.c" "camera_ov3660.c" "burst.c" "burst_sender.c" "diag.c" "local_signaling.c"
    "${WEBCAM_MAIN}/jpeg_frame.c" "${WEBCAM_MAIN}/udp_fast.c" "${WEBCAM_MAIN}/perf.c"
    "${WEBCAM_MAIN}/network_settings.c" "${WEBCAM_MAIN}/network_settings_values.c"
    "${WEBCAM_MAIN}/wifi_auth.c" "${WEBCAM_MAIN}/network_diagnostics.c" "${WEBCAM_MAIN}/network_probes.c"
    "${WEBCAM_MAIN}/cloud_settings.c" "${WEBCAM_MAIN}/cloud_settings_values.c" "${WEBCAM_MAIN}/cloud_auth_logic.c"
    "${WEBCAM_MAIN}/device_auth.c" "${WEBCAM_MAIN}/device_auth_values.c" "${WEBCAM_MAIN}/peer_authorization.c"
    "${WEBCAM_MAIN}/firebase_client.c" "${WEBCAM_MAIN}/cloud_signaling.c"
    "${WEBCAM_MAIN}/nvs_boot.c" "${WEBCAM_MAIN}/nvs_boot_values.c"
    INCLUDE_DIRS "." "${WEBCAM_MAIN}"
    PRIV_INCLUDE_DIRS "${WEBCAM_MAIN}/../vendor/esp-webrtc-solution/components/esp_peer/src"
    REQUIRES esp_wifi esp_netif nvs_flash esp_http_client esp_http_server esp_peer esp_timer mbedtls esp_system
        esp_hw_support esp_app_format esp_driver_uart esp_driver_usb_serial_jtag esp_driver_gpio
        wpa_supplicant lwip esp_mm esp_hal_pmu soc hal espressif__cjson espressif__esp32-camera
    WHOLE_ARCHIVE)
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=mbedtls_ssl_write" "-Wl,--wrap=mbedtls_ssl_read"
    "-Wl,--wrap=udp_socket_recvfrom_nowait")
