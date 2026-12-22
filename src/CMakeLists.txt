idf_component_register(
  SRCS "app_main.cpp" "ControlCore.cpp"
  INCLUDE_DIRS "."
  REQUIRES esp_event esp_http_server esp_netif esp_wifi nvs_flash
)