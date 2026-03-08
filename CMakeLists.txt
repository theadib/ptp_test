# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

target_include_directories(app PRIVATE ${ZEPHYR_BASE}/subsys/net/lib)

message(STATUS "my board type: ${BOARD} 🚀")

if(${BOARD} STREQUAL "frdm_mcxn947")
message(STATUS "Build type: ${BUILD_TYPE} 🚀")

# Include the fsl_gpio driver in HAL_NXP
set(ENET_path $ENV{ZEPHYR_BASE}/../modules/hal/nxp/mcux/mcux-sdk/drivers/enet)
# zephyr_sources(${ENET_path}/fsl_gpio.c)
zephyr_include_directories(${ENET_path})
endif()

project(ptp)
target_sources(app PRIVATE src/main.c)
