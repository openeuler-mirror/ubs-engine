add_subdirectory(message)

add_library(ubse_node_controller STATIC
        ubse_node_controller.cpp
        ubse_node_controller_module.cpp
        ubse_node_controller_collector.cpp
        ubse_node_controller_util.cpp
        ubse_node_api.cpp
        ubse_node_controller_query_api.cpp
        ubse_node_api_convert.cpp
        ubse_node_controller_master.cpp
        ubse_node_controller_agent.cpp
        ubse_node_info_api.cpp
        ubse_node_com_urma_collector.cpp
        ubse_node_info_serialize.cpp
)

target_include_directories(ubse_node_controller PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${SRC_DIR}/adapter_plugins/mti
        ${SRC_DIR}/adapter_plugins/syssentry
        ${SRC_DIR}/sdk/c/include
        ${SRC_DIR}/adapter_plugins/urma_uvs
        ${SRC_DIR}/include/adapter_plugins/mti)
target_link_libraries(ubse_node_controller PRIVATE
        ubse_com
        ubse_mti
        ubse_utils
        ubse_election
        ubse_context
        ubse_timer
        ubse_serial
        ubse_node_message
        ubse_ras
        api_server
        ubse_http
        ubse_config
        mem_controller
        ubse_urma_uvs
        ubse_security
        ubse_smbios
        syssentry
        ubse_sched_ext
        ubse_controller_includes)



add_library(ubse_node_controller_register_config OBJECT ubse_node_controller_register_config.cpp)
target_link_libraries(ubse_node_controller_register_config PRIVATE ubse_config ubse_utils ubse_controller_includes)

# add_ut(node_controller) 按 module 名链接 ${module} 目标，提供别名指向真实库
add_library(node_controller ALIAS ubse_node_controller)