add_library(ubse_os_util_it_mock STATIC
    ubse_os_util_it_mock.cpp
)

target_include_directories(ubse_os_util_it_mock PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/framework/misc
)
