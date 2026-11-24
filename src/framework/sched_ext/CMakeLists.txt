add_library(ubse_sched_ext STATIC
        ubse_sched_ext_registry.cpp)

target_include_directories(ubse_sched_ext PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ubse_sched_ext PRIVATE ubse_log)
