idf_component_register(
    SRCS "main.c"
         "badge_ai.c"
         "badge_album.c"
         "badge_ble.c"
         "badge_ble_store.c"
         "badge_ble_lifecycle.c"
         "badge_json.c"
         "badge_line.c"
         "badge_net.c"
         "badge_opencode.c"
         "badge_jpeg.c"
         "badge_png.c"
         "badge_prayer.c"
         "badge_prefs.c"
         "badge_profile.c"
         "badge_protocol.c"
         "badge_settings.c"
         "badge_state.c"
         "badge_sound.c"
         "badge_sprite.c"
         "badge_ui.c"
         "badge_workcard.c"
    INCLUDE_DIRS "."
    REQUIRES bsp bt esp_event esp_hw_support esp_http_client esp_netif esp_timer esp_wifi nvs_flash spiffs
)

# ESP-IDF 5.5.3 only applies WRITE_ENC to generated CCCDs. Wrap the private
# registration boundary so protected CCCDs also receive READ_ENC.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ble_att_svr_register")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-u,__wrap_ble_att_svr_register")
