set(MONO "${CMAKE_CURRENT_LIST_DIR}/../../build/loader-deps/monocypher-4.0.3/src")
if(NOT EXISTS "${MONO}/monocypher.c")
    message(FATAL_ERROR "Run python3 ../mono_source.py before configuring")
endif()
idf_component_register(SRCS "main.cpp" "bus.c" "ota.cpp" "${MONO}/optional/monocypher-ed25519.c" "${MONO}/monocypher.c"
  INCLUDE_DIRS "." "../../ch582" "${MONO}"
  PRIV_REQUIRES app_update mbedtls bt nvs_flash driver esp_pm esp_timer)
if(SOLIS_C3_LOOPBACK)
    target_sources(${COMPONENT_LIB} PRIVATE "loopback.c")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE SOLIS_C3_LOOPBACK)
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE SOLIS_C3_VERSION=${PROJECT_VER})
