#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"

namespace polyhouse::board {

constexpr uart_port_t kEnvironmentUart = UART_NUM_1;
constexpr int kEnvironmentTxGpio = 17;
constexpr int kEnvironmentRxGpio = 18;

constexpr spi_host_device_t kSdSpiHost = SPI2_HOST;
constexpr gpio_num_t kSdChipSelectGpio = GPIO_NUM_10;
constexpr gpio_num_t kSdMosiGpio = GPIO_NUM_11;
constexpr gpio_num_t kSdClockGpio = GPIO_NUM_12;
constexpr gpio_num_t kSdMisoGpio = GPIO_NUM_13;

}  // namespace polyhouse::board
