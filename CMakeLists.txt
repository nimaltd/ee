cmake_minimum_required(VERSION 3.16)

# The version is written once, in libnima.yml, so there is none here.
project(ee
    LANGUAGES   C
    DESCRIPTION "EEPROM emulation in the internal flash of an STM32, safe across a power cut"
    HOMEPAGE_URL "https://github.com/nimaltd/ee")

option(EE_BUILD_TESTS "Build the host unit tests" OFF)

# ee.h includes the platform main.h, which it does not ship, for the flash HAL.
# Point EE_CONFIG_DIR at the folder holding it, normally Core/Inc in a CubeMX
# project. The tests supply a stub instead.
if(EE_BUILD_TESTS AND NOT DEFINED EE_CONFIG_DIR)
    set(EE_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/test/stub")
endif()

add_library(ee STATIC src/ee.c)
add_library(nimaltd::ee ALIAS ee)

target_include_directories(ee PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)

target_compile_features(ee PUBLIC c_std_11)

if(DEFINED EE_CONFIG_DIR)
    target_include_directories(ee PUBLIC ${EE_CONFIG_DIR})
endif()

# ee locks through osal. Add nimaltd/osal to the build as well, with
# add_subdirectory(osal), before or after this one. The tests use a fake osal
# instead, which lets them hold or refuse the mutex, and build this target as a
# G4 with ee_config.h as it ships.
if(EE_BUILD_TESTS)
    target_include_directories(ee PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/test/fake)
    target_compile_definitions(ee PUBLIC TEST_FAMILY_G4)
else()
    target_link_libraries(ee PUBLIC nimaltd::osal)
endif()

if(EE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()
