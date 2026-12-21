idf_component_register(SRCS lr2021.c lr2021_ctl.c INCLUDE_DIRS . REQUIRES esp_common PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_timer heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
