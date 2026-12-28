add_library(ubse_node_message STATIC
        ubse_node_info_serial.cpp
        ubse_physical_link_serial.cpp
        ubse_node_payload_serial.cpp
)
target_include_directories(ubse_node_message PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ubse_node_message PUBLIC ubse_serial ubse_log PRIVATE boundscheck)
