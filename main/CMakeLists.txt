idf_component_register(
    SRC_DIRS "."
             "can"
             "config"
             "data"
             "display"
             "obd"
             "storage"
             "ui"
             "ui_v2"
             "ui_v2/fonts"
    INCLUDE_DIRS "."
                 "can"
                 "config"
                 "data"
                 "display"
                 "obd"
                 "storage"
                 "ui"
    REQUIRES lvgl esp_lcd esp_lcd_touch esp_lcd_touch_gt911 esp_timer nvs_flash
             driver freertos esp_system esp_wifi esp_event esp_netif lwip bt
             esp_hosted esp32_display_panel fatfs sdmmc esp_driver_sdmmc esp_hw_support
             esp_http_server app_update esp_driver_ppa esp_mm mbedtls spi_flash esp_partition
)

# Diagnosi lampi (solo su richiesta): ogni scrittura/cancellazione della flash
# nel log con l'ora. Attivare con: idf.py -DABARTH_FLASH_TRACE=1 build
if(ABARTH_FLASH_TRACE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ABARTH_FLASH_TRACE=1)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_flash_write" "-Wl,--wrap=esp_flash_erase_region" "-u __wrap_esp_flash_write" "-u __wrap_esp_flash_erase_region")
endif()
