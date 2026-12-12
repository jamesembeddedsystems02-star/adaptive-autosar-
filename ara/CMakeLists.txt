add_library(ara_shim STATIC
    src/binding.cpp
    src/core.cpp
)
add_library(ara::shim ALIAS ara_shim)

target_include_directories(ara_shim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ara_shim
    PUBLIC  Threads::Threads
    PRIVATE vsomeip3
)
target_compile_features(ara_shim PUBLIC cxx_std_17)
