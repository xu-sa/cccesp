idf_component_register(
    SRCS
        "src/Ccore.c"
        "src/CcoreCommands.c"
        "src/Ccoredata.c"
        "src/CcoreMem.c"
        "src/Ccoretoolkit.c"
        "src/utils/JsonBuilder.c"
        "src/utils/httphandler.c"
        "src/utils/parsers.c"
        "src/utils/Toolexecutor.c"
        "src/utils/filesystem.c"
        "src/utils/timestamp.c"
        "src/utils/JsonEscape.c"
    INCLUDE_DIRS
        "./include"
    PRIV_REQUIRES
        freertos
        json
        esp_http_client
        mbedtls
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE CLAW_ESP32)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -include
    freertos/FreeRTOS.h
    -Wno-error=char-subscripts
    -Wno-error=missing-braces
    -Wno-error=parentheses
    -Wno-error=return-mismatch
    -Wno-error=address
    -Wno-error=format-truncation
    -Wno-calloc-transposed-args
)

target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,claw_util_file_image_dir")
