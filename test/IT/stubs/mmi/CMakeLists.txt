# Link-time mock for RmObmmDevRead::GetNuma (ADDR borrow export numa lookup).
# Built as STATIC so --whole-archive can force-include its symbols into
# ubse_it_daemon, overriding the real ubse_mmi symbol at link time.

if(NOT BUILD_TESTS)
    return()
endif()

add_library(ubse_mmi_it_mock STATIC ubse_mmi_it_mock.cpp)
target_include_directories(ubse_mmi_it_mock PRIVATE
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/src/include
    ${PROJECT_SOURCE_DIR}/src/include/adapter_plugins/mmi
    ${PROJECT_SOURCE_DIR}/src/adapter_plugins/mmi
    ${PROJECT_SOURCE_DIR}/src/framework/misc
    ${CMAKE_BINARY_DIR}/include
)
