idf_component_register(SRCS mc_proto.c mt_proto.c mesh_crypto.c mesh_names.c mesh_radio.c mesh_modem.c mesh_plan.c mesh_scan.c mesh_spam.c mesh_svc.c mesh_store.c
                            flog.c monocypher/monocypher.c monocypher/monocypher-ed25519.c
                       INCLUDE_DIRS . REQUIRES lora lr2021
                       PRIV_REQUIRES mbedtls nvs_flash esp_timer esp_driver_gptimer esp_psram heap esp_partition spi_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-missing-field-initializers)
