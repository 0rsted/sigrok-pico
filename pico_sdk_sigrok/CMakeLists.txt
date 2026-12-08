# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.1.0)
set(toolchainVersion 13_3_Rel1)
set(picotoolVersion 2.1.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico CACHE STRING "Board type")

cmake_minimum_required(VERSION 3.13)

include(pico_sdk_import.cmake)

project(pico_sdk_sigrok C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
#See https://github.com/pico-coder/sigrok-pico/pull/63/  
#setting this allows the DTR to be ignored.  In addition to this, the use of 
#tud_cdc_connected should be replaced with tud_ready.
add_definitions(-DPICO_STDIO_USB_CONNECTION_WITHOUT_DTR=1)
pico_sdk_init()

add_executable(pico_sdk_sigrok
  pico_sdk_sigrok.c
  sr_device.c
  host_link.c
)

# 0 = baseline (21 digital + 3 analog), 1 = digital 26, 2 = digital 32
set(SIGROK_PICO_MODE 0 CACHE STRING "sigrok-pico channel mode")
# Second host port (CYD display) on UART0: GP0 = TX, GP1 = RX. Baseline only.
option(SIGROK_HOST_UART "Accept a UART host on GP0/GP1 in addition to USB" ON)
set(SIGROK_HOST_UART_BAUD 2000000 CACHE STRING "Baud rate of the UART host port")

# Input divider ratio x100 per analog channel (200 = 1k/1k divider, 0-6.6 V)
set(SIGROK_A0_DIV_X100 100 CACHE STRING "A0 input divider ratio x100")
set(SIGROK_A1_DIV_X100 100 CACHE STRING "A1 input divider ratio x100")
set(SIGROK_A2_DIV_X100 200 CACHE STRING "A2 input divider ratio x100")

target_compile_definitions(pico_sdk_sigrok PRIVATE
  PICO_MODE=${SIGROK_PICO_MODE}
  A0_DIV_X100=${SIGROK_A0_DIV_X100}
  A1_DIV_X100=${SIGROK_A1_DIV_X100}
  A2_DIV_X100=${SIGROK_A2_DIV_X100})
if (SIGROK_HOST_UART)
  if (NOT SIGROK_PICO_MODE EQUAL 0)
    message(FATAL_ERROR "SIGROK_HOST_UART requires SIGROK_PICO_MODE=0 (baseline)")
  endif()
  target_compile_definitions(pico_sdk_sigrok PRIVATE
    HOST_UART_EN=1
    HOST_UART_BAUD=${SIGROK_HOST_UART_BAUD})
endif()

pico_enable_stdio_usb(pico_sdk_sigrok 1)
pico_enable_stdio_uart(pico_sdk_sigrok 0)

pico_add_extra_outputs(pico_sdk_sigrok)

target_link_libraries(
    pico_sdk_sigrok 
    pico_stdlib
    hardware_adc
    hardware_dma
    hardware_pio
    hardware_sync
#    hardware_sio
#    hardware_gpio
#    hardware_timer
    pico_multicore
    pico_stdio_usb
)
