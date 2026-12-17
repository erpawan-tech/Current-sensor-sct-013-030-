# Application component: every .cpp under src/
file(GLOB_RECURSE APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

idf_component_register(
    SRCS ${APP_SOURCES}
    INCLUDE_DIRS "."
    REQUIRES freertos esp_system esp_hw_support esp_timer log driver esp_adc esp_driver_gptimer esp_driver_i2c esp_driver_uart nvs_flash)
