add_library(ubse_mmi_it_mock STATIC
    ubse_mmi_it_mock.cpp
)

target_include_directories(ubse_mmi_it_mock PRIVATE
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/adapter_plugins/mmi
    ${PROJECT_SOURCE_DIR}/src/controllers/include
)
