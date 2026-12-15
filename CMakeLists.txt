cmake_minimum_required(VERSION 3.16)

# For a CMake project that does not use libnima. In your CMakeLists.txt:
#
#   add_subdirectory(osal)
#   add_subdirectory(ee)
#   target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::ee)
#
# INTERFACE on purpose, the same kind of target libnima writes: ee.c is
# compiled as part of your own target, so it finds main.h and the HAL with your
# include paths and defines. The host tests are a project of their own, in test/.

add_library(ee_lib INTERFACE)
add_library(nimaltd::ee ALIAS ee_lib)

target_sources(ee_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/ee.c)
target_include_directories(ee_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(ee_lib INTERFACE c_std_11)

# ee locks through osal. Add it to the build as well, with
# add_subdirectory(osal), before or after this one.
target_link_libraries(ee_lib INTERFACE nimaltd::osal)
