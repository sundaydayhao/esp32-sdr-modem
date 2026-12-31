# Host test suite: production firmware sources compiled for the PC.
# Drive it with tests/run.py; labels select the suite (unit, integration, ui).
cmake_minimum_required(VERSION 3.16)
project(sdr_host_tests C)
enable_testing()

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(MAIN "${REPO}/main")
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
# The tests rely on assert(); never let a build type disable it.
add_compile_options(-O2 -g -UNDEBUG)

# Portable firmware modules. A test links only the objects it references.
set(PORTABLE
    adsb audio_decim dsp modem_image provision_codec psk_codec psk_modes psk_rx psk_tx rsid rtlsdr_tuner rx_history
    sdr_audio_stream sdr_demod sdr_digital sdr_map sdr_ook sdr_presets sdr_record sdr_scan sdr_seek sdr_types
    spectrum voice_playout voice_protocol voice_resample)
list(TRANSFORM PORTABLE PREPEND "${MAIN}/")
list(TRANSFORM PORTABLE APPEND ".c")
add_library(firmware STATIC ${PORTABLE}
    "${REPO}/components/psk_rtty/psk_rtty.c" support/stubs/esp_timer_stub.c)
target_include_directories(firmware PUBLIC support support/stubs "${MAIN}"
    "${REPO}/components/psk_rtty/include")
target_link_libraries(firmware PUBLIC m)

# Same Codec2 sources and embedded codebooks as the firmware; libc allocator.
include("${REPO}/components/codec2/sources.cmake")
add_library(codec2_host STATIC ${C2_SOURCES})
target_include_directories(codec2_host PUBLIC
    "${REPO}/components/codec2/vendor/src" "${REPO}/components/codec2/include")
target_compile_definitions(codec2_host PUBLIC CODEC2_MODE_EN_DEFAULT=0 CODEC2_MODE_700C_EN=1
    PRIVATE __EMBEDDED__ codec2_malloc=malloc codec2_calloc=calloc codec2_free=free)
target_compile_options(codec2_host PRIVATE -w)
target_link_libraries(codec2_host PUBLIC m)

function(sdr_executable name source)
    add_executable(${name} ${source} ${ARGN})
    target_compile_options(${name} PRIVATE -Wall)
    target_link_libraries(${name} PRIVATE firmware)
endfunction()

function(sdr_case label test_name)
    add_test(NAME ${test_name} COMMAND ${ARGN})
    set_tests_properties(${test_name} PROPERTIES LABELS ${label} TIMEOUT 900)
endfunction()

# ---- unit -------------------------------------------------------------------
foreach(name adsb ook provision_codec rsid rtlsdr_tuner rx_history sdr_config sdr_digital sdr_map sdr_record sdr_scan sdr_seek spectrum)
    sdr_executable(test_${name} unit/test_${name}.c)
    sdr_case(unit ${name} test_${name})
endforeach()
foreach(name sdr_demod audio_stream)
    sdr_executable(test_${name} unit/test_${name}.c support/sdr_signal.c)
    sdr_case(unit ${name} test_${name})
endforeach()
# Includes psk_rtty.c directly to reach the decoder internals.
add_executable(test_viterbi unit/test_viterbi.c "${MAIN}/psk_codec.c")
target_include_directories(test_viterbi PRIVATE "${MAIN}" "${REPO}/components/psk_rtty/include")
target_link_libraries(test_viterbi PRIVATE m)
sdr_case(unit viterbi test_viterbi)
sdr_executable(test_voice_protocol unit/test_voice_protocol.c)
target_link_libraries(test_voice_protocol PRIVATE codec2_host)
sdr_case(unit voice_protocol test_voice_protocol)

# ---- integration ------------------------------------------------------------
sdr_executable(test_psk_loopback integration/test_psk_loopback.c)
sdr_case(integration psk_loopback.clean test_psk_loopback)
sdr_case(integration psk_loopback.low_level test_psk_loopback 0.20 0 0)
sdr_case(integration psk_loopback.noisy test_psk_loopback 0.35 600 0)
sdr_case(integration psk_loopback.freq_offset test_psk_loopback 1.0 0 -3)

sdr_executable(test_psk_rate integration/test_psk_rate.c)
sdr_case(integration psk_rate.4k test_psk_rate)
foreach(offset -20 20)
    sdr_case(integration psk_rate.8PSK1200F.offset${offset} test_psk_rate 8PSK1200F ${offset})
endforeach()
# K=16 modes are slow: short payload, with and without a dropped symbol.
sdr_executable(test_psk_rate_k16 integration/test_psk_rate.c)
target_compile_definitions(test_psk_rate_k16 PRIVATE PAYLOAD_BYTES=512)
foreach(mode 8PSK125F 8PSK250F)
    foreach(drops 0 1)
        sdr_case(integration psk_rate.${mode}.drop${drops} test_psk_rate_k16 ${mode} 0 ${drops})
    endforeach()
endforeach()

sdr_executable(test_sdr_psk_link integration/test_sdr_psk_link.c support/sdr_signal.c)
sdr_case(integration sdr_psk_link test_sdr_psk_link)
sdr_executable(test_image_link integration/test_image_link.c)
sdr_case(integration image_link test_image_link)
foreach(name voice_link sdr_voice_link)
    sdr_executable(test_${name} integration/test_voice_link.c)
    target_link_libraries(test_${name} PRIVATE codec2_host)
    sdr_case(integration ${name} test_${name})
endforeach()
target_compile_definitions(test_sdr_voice_link PRIVATE SDR_FRONTEND)

# ---- ui ---------------------------------------------------------------------
# Needs LVGL, which the ESP-IDF component manager downloads on the first
# firmware build; skipped on machines (and CI) without it.
if(EXISTS "${REPO}/managed_components/lvgl__lvgl/src")
    add_subdirectory(ui)
endif()
