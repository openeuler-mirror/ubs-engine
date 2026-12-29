# Link-time mock for UbseOsUtil::GetNumaIdByPid (ADDR borrow pid -> numa).
# Built as STATIC so --whole-archive can force-include its symbols into
# ubse_it_daemon, overriding the real ubse_utils symbol at link time.

if(NOT BUILD_TESTS)
    return()
endif()

add_library(ubse_os_util_it_mock STATIC ubse_os_util_it_mock.cpp)
target_include_directories(ubse_os_util_it_mock PRIVATE
    ${PROJECT_SOURCE_DIR}/src/framework/misc
    ${PROJECT_SOURCE_DIR}/src/include
    ${CMAKE_BINARY_DIR}/include
)
