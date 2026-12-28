idf_component_register(SRCS lora_phy.c lora_limit.c lora_replay.c lora_simd_s3.c lora_simd_s3.S lora_fft_s3.S
                       INCLUDE_DIRS . LDFRAGMENTS linker.lf)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
