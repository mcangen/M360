# Tube360 para o console: o mesmo src/main.cpp, ligado ao vulkan4xenon e ao SDL-xenon.
# Use tools/build-xbox.sh (gera os shaders do Xenos e chama o CMake com o toolchain do xsdk).
cmake_minimum_required(VERSION 3.25)
project(tube360_x360 C CXX)
include(../text.cmake)
find_package(SDL3 REQUIRED CONFIG)
set(V4X ${V4X_DIR})
add_executable(tube360 ../src/main.cpp shaders_bundle.c)
target_compile_features(tube360 PRIVATE cxx_std_20)
target_compile_options(tube360 PRIVATE -O2 -Wall -Wno-missing-field-initializers)
target_include_directories(tube360 PRIVATE ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/../src ${CMAKE_CURRENT_LIST_DIR}/../third_party
  ${V4X}/include ${V4X}/third_party/vulkan-headers/include)
target_link_libraries(tube360 PRIVATE tube360-text ${V4X}/build/libvulkan4xenon.a SDL3::SDL3-static)
set_property(TARGET tube360 APPEND PROPERTY LINK_DEPENDS ${V4X}/build/libvulkan4xenon.a)
target_sources(tube360 PRIVATE ffmpeg-libc.c player-fault.c)
target_link_options(tube360 PRIVATE -Wl,--wrap=pthread_create -Wl,--wrap=xsdk_audio_next_frame)
include(../ffmpeg.cmake)
include(../net.cmake)
# Title ID propio ("XM36"), distinto de los de K360, T360 y Tube360, y nombre que muestra Aurora.
xsdk_add_xex(tube360 TITLE_ID 0x584D3336 NAME "M360" VERSION 0.2.0.0)
