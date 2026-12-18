# ESP-IDF 5.5, CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y
idf_component_register(SRCS "frame.cpp" "panel.cpp" "network.cpp" INCLUDE_DIRS "."
    REQUIRES esp_timer esp_netif esp_http_client mbedtls json)

target_compile_definitions(${COMPONENT_LIB} PUBLIC SNOW_SIZE=480)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
