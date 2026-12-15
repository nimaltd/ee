# The host tests, a CMake project of their own: python test/run_tests.py builds
# and runs them. The CMakeLists.txt at the top of the repository is the one for
# your application, and has nothing of the tests.
cmake_minimum_required(VERSION 3.16)
project(ee_tests LANGUAGES C)
enable_testing()

# ee as the tests build it. The stub main.h stands in for your project's, and the
# osal in fake/ for the real one. Built as a G4, with ee_config.h as it ships.
add_library(ee STATIC ../src/ee.c)
target_include_directories(ee PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/stub
    ${CMAKE_CURRENT_SOURCE_DIR}/fake)
target_compile_definitions(ee PUBLIC TEST_FAMILY_G4)
target_compile_features(ee PUBLIC c_std_11)

# Unity is vendored in test/unity. It is third party code, so it is built as its
# own target and is deliberately left out of this project's -Werror.
add_library(unity STATIC unity/unity.c)
target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unity)

set(EE_WARNINGS -Wall -Wextra -Wpedantic -Werror)

# ee reaches the RTOS only through osal, and the fake osal in fake/ lets the
# tests hold or refuse the mutex at will, so there is no build per RTOS: those
# are osal's tests to run. There is one build per kind of flash instead.

# A G4, with ee_config.h exactly as it ships.
add_executable(test_ee test_ee.c)
target_link_libraries(test_ee PRIVATE ee unity)
target_include_directories(test_ee PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/stub)

# One family of each kind the stub models. Defining the include guard of
# ee_config.h skips the shipped file, and EE_ADDRESS becomes a variable, so the
# tests can put the two pages anywhere. The definitions are PUBLIC so the test
# file is built with the same settings as the library it tests.
set(EE_TARGETS ee test_ee)

function(ee_suite name family)
    add_library(ee_${name} STATIC ${CMAKE_CURRENT_SOURCE_DIR}/../src/ee.c)
    target_include_directories(ee_${name} PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
        ${CMAKE_CURRENT_SOURCE_DIR}/stub
        ${CMAKE_CURRENT_SOURCE_DIR}/fake)
    target_compile_definitions(ee_${name} PUBLIC
        TEST_FAMILY_${family}
        TEST_ADDRESS
        EE_CONFIG_H
        EE_ADDRESS=test_ee_address
        EE_TIMEOUT_MUTEX_MS=250U
        ${ARGN})
    target_compile_features(ee_${name} PUBLIC c_std_11)

    add_executable(test_ee_${name} test_ee.c)
    target_link_libraries(test_ee_${name} PRIVATE ee_${name} unity)

    add_test(NAME ee_${name} COMMAND test_ee_${name})
    set(EE_TARGETS ${EE_TARGETS} ee_${name} test_ee_${name} PARENT_SCOPE)
endfunction()

ee_suite(g4 G4)
ee_suite(h5 H5)
ee_suite(f4 F4)
ee_suite(l0 L0)
ee_suite(h7 H7)

# An F4 on a supply below 2.1 V, which can only write a byte at a time.
ee_suite(f4_1v8 F4 VDD_VALUE=1800U)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(target ${EE_TARGETS})
        target_compile_options(${target} PRIVATE ${EE_WARNINGS})
    endforeach()
endif()

add_test(NAME ee_shipped COMMAND test_ee)
