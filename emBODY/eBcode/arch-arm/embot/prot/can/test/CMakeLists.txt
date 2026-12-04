# Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
# Author:  Marco Accame
# email:   marco.accame@iit.it
#
# Host build (Linux, WSL, macOS, Windows w/ MSVC or MinGW) of embot::prot::can and of its tests / tools:
# - roundtrip:    the test of the Sender / Receiver API (see README.md)
# - compat:       the legacy API test built against this code (the comparison against devel stays in run_tests.sh)
# - tostrings:    it prints the to_string() of every motor message filled w/ known values
# - canpayloadof: the command line tool that forms / decodes the payload of a CAN message
#
# usage:
#   cmake -S . -B build -DICUB_FWSH=~/rob/icub-firmware-shared
#   cmake --build build
#   ctest --test-dir build        (it runs roundtrip)
#
# ICUB_FWSH is the folder of icub-firmware-shared (it holds embot/core). if not given, it is searched beside icub-firmware.

cmake_minimum_required(VERSION 3.16)
project(embot_prot_can_host LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard: 17 or 20")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# this file is in icub-firmware/emBODY/eBcode/arch-arm/embot/prot/can/test
set(CAN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
get_filename_component(ICUB_FW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../.. ABSOLUTE)
set(ICUB_FWSH ${ICUB_FW_ROOT}/../icub-firmware-shared CACHE PATH "folder of icub-firmware-shared")
get_filename_component(ICUB_FWSH ${ICUB_FWSH} ABSOLUTE)
set(CORE_DIR ${ICUB_FWSH}/embot/core)
if(NOT EXISTS ${CORE_DIR}/embot_core_binary.cpp)
    message(FATAL_ERROR "cannot find ${CORE_DIR}/embot_core_binary.cpp: use -DICUB_FWSH=<folder of icub-firmware-shared>")
endif()

# the sanitizers are available w/ gcc / clang on linux and macOS, not w/ MinGW on windows
if(WIN32)
    set(EMBOT_SANITIZE_DEFAULT OFF)
else()
    set(EMBOT_SANITIZE_DEFAULT ON)
endif()
option(EMBOT_SANITIZE "build w/ address and undefined behaviour sanitizers (gcc / clang only)" ${EMBOT_SANITIZE_DEFAULT})

# the library w/ embot::prot::can as on the boards
add_library(embot_prot_can STATIC
    ${CAN_DIR}/embot_prot_can.cpp
    ${CAN_DIR}/embot_prot_can_motor_polling.cpp
    ${CAN_DIR}/embot_prot_can_motor_periodic.cpp
    ${CAN_DIR}/embot_prot_can_analog_polling.cpp
    ${CAN_DIR}/embot_prot_can_analog_periodic.cpp
    ${CAN_DIR}/embot_prot_can_inertial_periodic.cpp
    ${CAN_DIR}/embot_prot_can_skin_periodic.cpp
    ${CAN_DIR}/embot_prot_can_bootloader.cpp
    ${CORE_DIR}/embot_core_binary.cpp
)
target_include_directories(embot_prot_can PUBLIC ${CAN_DIR} ${CORE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/stub)

if(EMBOT_SANITIZE AND (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"))
    target_compile_options(embot_prot_can PUBLIC -fsanitize=address,undefined)
    target_link_options(embot_prot_can PUBLIC -fsanitize=address,undefined)
endif()

add_executable(roundtrip roundtrip.cpp)
target_link_libraries(roundtrip PRIVATE embot_prot_can)

add_executable(compat compat.cpp)
target_link_libraries(compat PRIVATE embot_prot_can)

add_executable(tostrings tostrings.cpp)
target_link_libraries(tostrings PRIVATE embot_prot_can)

# canpayloadof takes the values of SET_MOTOR_PARAM and SET from the tables of fields of embot (basic::Fields), 
# which are not in older versions of embot_prot_can_motor.h: w/ them the tool is not built
file(STRINGS ${CAN_DIR}/embot_prot_can_motor.h EMBOT_HAS_FIELDS REGEX "struct Fields")
if(EMBOT_HAS_FIELDS)
    add_executable(canpayloadof canpayloadof/canpayloadof.cpp)
    target_link_libraries(canpayloadof PRIVATE embot_prot_can)
    if(MINGW)
        # a self contained .exe: no need of the MinGW dlls in the PATH
        target_link_options(canpayloadof PRIVATE -static)
    endif()
else()
    message(STATUS "canpayloadof is not built: embot_prot_can_motor.h has no basic::Fields (it is older than the tool)")
endif()
if(MSVC)
    # MSVC: accept utf-8 sources, conforming C++, no warnings about the standard C functions
    target_compile_options(embot_prot_can PUBLIC /utf-8 /permissive- /Zc:__cplusplus)
    target_compile_definitions(embot_prot_can PUBLIC _CRT_SECURE_NO_WARNINGS)
endif()

enable_testing()
add_test(NAME roundtrip COMMAND roundtrip)
