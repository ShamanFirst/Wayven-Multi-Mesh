idf_component_register(SRCS main.c dev_cfg.c net.c names.c api.c web.c cert.c sbuf.c ota.c ble.c lz.c sync.c INCLUDE_DIRS .
    PRIV_REQUIRES mesh lora lr2021 json esp_wifi esp_netif esp_event nvs_flash esp_http_server esp_https_server esp-tls esp_timer esp_psram heap
                  bt app_update bootloader_support esp_driver_gpio esp_driver_tsens mbedtls esp_partition esp_app_format
    EMBED_FILES "www/index.html.gz" "www/pl.js.gz" "www/en.js.gz" "www/de.js.gz" "www/el.js.gz" "www/es.js.gz" "www/fr.js.gz" "www/it.js.gz" "www/nl.js.gz" "www/ru.js.gz" "www/medium.woff2" "www/bold.woff2")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
# The page is built from firmware/web by tools/gen_web.py whenever one of its sources changes.
idf_build_get_property(py PYTHON)
set(web ${CMAKE_CURRENT_LIST_DIR}/../web)
file(GLOB lang ${web}/lang/*.json)
set(made index.html pl.js en.js de.js el.js es.js fr.js it.js nl.js ru.js)
list(TRANSFORM made PREPEND ${CMAKE_CURRENT_LIST_DIR}/www/)
list(TRANSFORM made APPEND .gz)
add_custom_command(OUTPUT ${made}
    COMMAND ${py} ${CMAKE_CURRENT_LIST_DIR}/../../tools/gen_web.py
    DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../../docs/assets/wayven-multi-mesh-logo-dark.svg ${web}/index.html ${web}/style.css ${web}/app.js ${web}/icons.json ${lang} ${CMAKE_CURRENT_LIST_DIR}/../../tools/gen_web.py VERBATIM)
add_custom_target(multimesh_page DEPENDS ${made})
add_dependencies(${COMPONENT_LIB} multimesh_page)
