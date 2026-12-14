idf_component_register(
    SRCS "cloud_auth_logic.c" "cloud_settings.c" "cloud_settings_values.c"
         "cloud_signaling.c" "device_auth.c" "device_auth_values.c"
         "firebase_client.c" "jpeg_frame.c" "network_diagnostics.c"
         "network_probes.c" "network_settings.c" "network_settings_values.c"
         "nvs_boot.c" "nvs_boot_values.c" "peer_authorization.c"
         "perf.c" "udp_fast.c" "wifi_auth.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS
        "../../esp_webcam/vendor/esp-webrtc-solution/components/esp_peer/src"
    REQUIRES esp_wifi esp_netif nvs_flash esp_http_client esp_timer mbedtls
        esp_system esp_hw_support esp_app_format esp_driver_uart
        esp_driver_usb_serial_jtag wpa_supplicant lwip esp_peer
        espressif__cjson
    # Include the strong UDP hook even though esp_peer already supplies a weak
    # definition; otherwise the linker need not extract udp_fast.c.
    WHOLE_ARCHIVE)
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=mbedtls_ssl_write" "-Wl,--wrap=mbedtls_ssl_read"
    "-Wl,--wrap=udp_socket_recvfrom_nowait")
