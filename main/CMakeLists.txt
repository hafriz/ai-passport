idf_component_register(
    SRCS "main.c"
         "badge_ble.c"
         "badge_ble_store.c"
         "badge_ble_lifecycle.c"
         "badge_line.c"
         "badge_png.c"
         "badge_profile.c"
         "badge_protocol.c"
         "badge_state.c"
         "badge_sprite.c"
         "badge_ui.c"
         "badge_workcard.c"
    INCLUDE_DIRS "."
    REQUIRES bsp bt esp_hw_support esp_timer json nvs_flash
)

# ESP-IDF 5.5.3 only applies WRITE_ENC to generated CCCDs. Wrap the private
# registration boundary so protected CCCDs also receive READ_ENC.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ble_att_svr_register")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-u,__wrap_ble_att_svr_register")
