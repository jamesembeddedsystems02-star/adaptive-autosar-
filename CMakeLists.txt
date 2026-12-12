cmake_minimum_required(VERSION 3.16)
project(adaptive_autosar_ethernet_demo VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)
find_package(vsomeip3 3.4 REQUIRED)   # installed by scripts/install_deps.sh

add_compile_options(-Wall -Wextra -Wpedantic)

# Optional sanitizer build, e.g. -DSANITIZE=address,undefined or -DSANITIZE=thread
set(SANITIZE "" CACHE STRING "Comma separated -fsanitize= list (empty = off)")
if(SANITIZE)
    add_compile_options(-fsanitize=${SANITIZE} -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${SANITIZE})
endif()

add_subdirectory(ara)   # minimal ara::core / ara::com / ara::log shim + SOME/IP binding
add_subdirectory(gen)   # generated-style RadarService proxy & skeleton

add_executable(radar_provider apps/radar_provider/main.cpp)
target_include_directories(radar_provider PRIVATE apps/common)
target_link_libraries(radar_provider PRIVATE radar_service)

add_executable(fusion_consumer apps/fusion_consumer/main.cpp)
target_include_directories(fusion_consumer PRIVATE apps/common)
target_link_libraries(fusion_consumer PRIVATE radar_service)

option(BUILD_TESTS "Build the unit tests" ON)
if(BUILD_TESTS)
    enable_testing()
    add_executable(unit_tests tests/unit/test_main.cpp)
    target_link_libraries(unit_tests PRIVATE radar_service)
    add_test(NAME unit_tests COMMAND unit_tests)
endif()
