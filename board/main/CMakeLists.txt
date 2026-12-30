idf_component_register(SRCS "app.cpp" "gallery.cpp" "scenecard.cpp" "devices.cpp" "display.cpp" "settings.cpp" "provision.cpp" "music.cpp" "audio_out.cpp" "decoder.cpp" "m4a.cpp"
    INCLUDE_DIRS "." "esp_codec/include" "esp_codec/include/decoder" "esp_codec/include/decoder/impl"
    EMBED_FILES "MEILI30.BIN"
    REQUIRES esp_pm esp_driver_usb_serial_jtag snow mbedtls esp_driver_gpio esp_driver_spi esp_driver_i2c esp_lcd esp_wifi esp_event nvs_flash esp_psram lwip esp_netif esp_hw_support esp_timer sdmmc fatfs esp_driver_sdmmc esp_driver_i2s)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)

set_source_files_properties(decoder.cpp PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-unused-function;-Wno-maybe-uninitialized")

target_link_libraries(${COMPONENT_LIB} PUBLIC "${CMAKE_CURRENT_LIST_DIR}/esp_codec/lib/esp32s3/libesp_audio_codec.a")
