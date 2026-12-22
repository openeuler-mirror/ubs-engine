add_library(ubse_controller_api STATIC
        ubse_mem_controller_addr_api.cpp
        ubse_mem_controller_api_common.cpp
        ubse_mem_controller_common_api.cpp
        ubse_mem_controller_fd_api.cpp
        ubse_mem_controller_helper.cpp
        ubse_mem_controller_numa_api.cpp
        ubse_mem_controller_share_api.cpp
        ../flow/ubse_mem_share_capabilities.cpp
        ../agent_executor/ubse_mem_obj_executor.cpp
        ../rpc/forward/ubse_mem_addr_forward.cpp
        ../rpc/forward/ubse_mem_fd_forward.cpp
        ../rpc/forward/ubse_mem_numa_forward.cpp
        ../rpc/forward/ubse_mem_share_forward.cpp
        ../ubse_mem_share_store.cpp
)
target_link_libraries(ubse_controller_api PUBLIC ubse_controller_rpc ubse_controller_message PRIVATE ubse_mem_scheduler ubse_mem_controller_debt)
target_include_directories(ubse_controller_api PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/src/controllers/include
)


target_include_directories(ubse_controller_api PRIVATE
    $<TARGET_PROPERTY:ubse_log,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_utils,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_com,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_config,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_context,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_timer,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_mmi,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_election,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:api_server,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_http,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_serial,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_node_controller,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:trace_context,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:ubse_ipc_server,INTERFACE_INCLUDE_DIRECTORIES>
)