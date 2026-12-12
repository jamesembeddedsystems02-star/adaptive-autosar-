add_library(radar_service STATIC
    src/radar_service_proxy.cpp
    src/radar_service_skeleton.cpp
)
target_include_directories(radar_service PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(radar_service PUBLIC ara::shim)
