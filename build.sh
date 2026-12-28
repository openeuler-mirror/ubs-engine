#!/bin/bash

#
# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MatrixEngine is licensed under Mulan PSL v2.
# You can use this software according to the terms and conditions of the Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at:
#          http://license.coscl.org.cn/MulanPSL2
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
# EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
# MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
# See the Mulan PSL v2 for more details.
#

###
### build.sh --- build project
###
### Usage:
###     build.sh <target> [-T <type>] [-D] [-C] [-t <target>]
###
### Options:
###     <target>                Build target used by Make
###     -h | --help             Show help message
###     -D | --debug            Build debug version
###     -C | --coverage         Generate coverage report files
###     -H | --http-server      Start http server for coverage report
###     -c | --clean            Clean build directory
###     -j | --jobs             Specifying running jobs for make
###     -v | --verbose          Verbose output
###     -V | --deploy-version   Release version for deploy
###     -t | --target           Specifying build target, default is `all`
###                             Supported targets:
###                                 all             build all target in source code
###                                 test            build all tests in test/ directory
###     -T | --type             Build type
###                             Supported targets:
###                                 Debug           Provides detailed debugging information with no optimizations
###                                 Release         Optimizes for performance with no debugging information
###                                 RelWithDebInfo  Optimizes for performance while retaining debugging information
###                                 MinSizeRel      Optimizes for the smallest binary size
###     --asan                  Enable AddressSanitizer (ASAN)
###     --lsan                  Enable LeakSanitizer (LSAN)
###     --tsan                  Enable ThreadSanitizer (TSAN)
###     --ubsan                 Enable UndefinedBehaviorSanitizer (UBSAN)
set -euo pipefail

# 函数内命令（后台命令）失败时，立即退出函数
 set -o errtrace
# 脚本内命令（前台命令）失败时，立即退出脚本
 set -o errexit

# 获取当前脚本的绝对路径
SCRIPT_DIR="$(readlink -f "$0")"

# 脚本错误处理
trap_error() {
    echo "================================================================="
    echo "Error occurred in script at line: $SCRIPT_DIR:${BASH_LINENO[0]}"
    echo "Error occurred in command: $BASH_COMMAND"
    echo "Call stack:"
    for i in "${!FUNCNAME[@]}"; do
        # 只打印非空行号
        if [[ "${BASH_LINENO[i]}" != "0" ]]; then
            echo "  ${FUNCNAME[i + 1]} at line ${BASH_LINENO[i]}"
        fi
    done
    echo "================================================================="
    exit 1
}

# 脚本出错时捕获错误，并执行 trap_error 处理错误
trap 'trap_error ${LINENO}' ERR
# 脚本退出时，恢复到脚本的执行目录
trap 'cd "${PROJECT_ROOT_DIR}"; echo "Script exited with status $?"; exit' EXIT

# 定义构建类型与构建目录的映射
declare -A BUILD_DIRS=(
    ["Debug"]="cmake-build-debug"
    ["Release"]="cmake-build-release"
    ["RelWithDebInfo"]="cmake-build-relwithdebinfo"
    ["MinSizeRel"]="cmake-build-minsizerel"
)

# 获取项目根目录（目前为构建脚本所在目录）
PROJECT_ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" >/dev/null 2>&1 && pwd)"

output_dir="${PROJECT_ROOT_DIR}/output"

build_target="all"
build_type="Release"
build_dir="cmake-build-release"
std="17" # CXX 语言版本
generator="Unix Makefiles"

enable_coverage="OFF"
enable_test="OFF"
enable_it_tests="OFF"
enable_ft="OFF"
skip_run_tests="OFF"
force_colored_output="OFF"
deploy_version="2.0.0.B098"
enable_ub="ON"
enable_pre_commit="OFF"
enable_http_server="OFF"
enable_asan="OFF"
enable_lsan="OFF"
enable_tsan="OFF"
enable_ubsan="OFF"
toolchain_file=""
is_build_project="false"
enable_clean="OFF"

# 判断是否在流水线构建
build_in_ci=false
if [[ "$is_build_project" == 'true' ]]; then
    echo "Current build in ci env."
    build_in_ci=true
fi

# 设置默认的并发数为 CPU 线程数
jobs=$(nproc)

# 非流水线构建
if [[ "$build_in_ci" != true ]]; then
    # 本地构建减 2 防止 100% CPU 占用
    jobs=$((jobs > 2 ? jobs - 2 : jobs))
    if command -v ninja >/dev/null 2>&1; then
        generator="Ninja"
        echo "Ninja is installed. Generator set to: $generator"
    else
        echo "Ninja is not installed."
        echo "You can install Ninja using the following command:"
        echo "For openEuler: sudo dnf install ninja-build"
        echo "For Windows: You can download it from https://github.com/ninja-build/ninja/releases"
    fi
fi

FAILURE='[\033[1;31mFAILED\033[0;39m]'

# 日志打印辅助函数
function log_info() {
    LOG_FILE="${build_dir}/build.log"
    if [ $# -lt 1 ]; then
        return
    fi
    echo "$(date +"%F %T") [INFO] $*" >>"$LOG_FILE"
    echo "$(date +"%F %T") [INFO] $*"
}

function echo_failure() {
    echo -e "RackManager project : $FAILURE"
}

# 解析 help 信息并打印，help 信息放在文件头
# 注意：脚本内其他地方不要以 ### 开头进行注释
function help() {
    sed -rn 's/^### ?//;T;p;' "$0"
}

# 脚本参数解析
function parse_args() {
    trans_params=()
    local trans_flag=false
    while [[ $# -gt 0 ]]; do
        case "$1" in
        -h | --help)
            help
            exit
            ;;
        -D | --debug)
            build_type='Debug'
            shift
            ;;
        -T | --type)
            if [[ $# -gt 1 && "$2" != "-"* ]]; then
                build_type="$2"
                shift 2
            else
                log_info "Error: Argument required after -T | --type."
                exit 1
            fi
            ;;
        -t | --target)
            if [[ $# -gt 1 && "$2" != "-"* ]]; then
                build_target="$2"
                shift 2
            else
                log_info "Error: Argument required after -t|--target."
                exit 1
            fi
            ;;
        -C | --coverage)
            enable_coverage='ON'
            shift
            ;;
        -H | --http-server)
            enable_http_server='ON'
            shift
            ;;
        -c | --clean)
            enable_clean='ON'
            shift
            ;;
        -j | --jobs)
            if [[ $# -gt 1 && "$2" != "-"* ]]; then
                jobs="$2"
                shift 2
            else
                log_info "Error: Argument required after -j|--jobs."
                exit 1
            fi
            ;;
        --std)
            if [[ $# -gt 1 && "$2" != "-"* ]]; then
                std="$2"
                shift 2
            else
                log_info "Error: Argument required after --std, like --std 14."
                exit 1
            fi
            ;;
        -v | --verbose)
            export VERBOSE=1
            shift
            ;;
        -V | --deploy-version)
            if [[ $# -gt 1 && "$2" != "-"* ]]; then
                deploy_version="$2"
                shift 2
            else
                log_info "Error: Argument required after --deploy-version, like --deploy-version 2.0.0.B099"
                exit 1
            fi
            ;;
        --skip-run-tests)
            skip_run_tests='ON'
            shift
            ;;
        --asan)
            enable_asan='ON'
            shift
            ;;
        --lsan)
            enable_lsan='ON'
            shift
            ;;
        --tsan)
            enable_tsan='ON'
            shift
            ;;
        --ubsan)
            enable_ubsan='ON'
            shift
            ;;
        --ninja)
            generator='Ninja'
            shift
            ;;
        --make)
            generator='Unix Makefiles'
            shift
            ;;
        --hccs)
            enable_ub='OFF'
            shift
            ;;
        --ub)
            enable_ub='ON'
            shift
            ;;
        --pre-commit)
            enable_pre_commit='ON'
            shift
            ;;
        --)
            trans_flag=true
            shift
            ;;
        *)
            if $trans_flag; then
                trans_params+=("$1")
            else
                # 否则，可能是未识别的选项或默认的目标（取决于具体需求）
                [ "$1" != "" ] && build_target="$1"
            fi
            shift
            ;;
        esac
    done
}

function clean() {
    local target_dirs=()
    case "$1" in
    "package")
        target_dirs+=("${build_dir}")
        target_dirs+=("${output_dir}")
        ;;
    "package_all_in_one")
        target_dirs+=("${build_dir}")
        target_dirs+=("${output_dir}")
        ;;
    *)
        target_dirs+=("${build_dir}")
        ;;
    esac

    for target_dir in "${target_dirs[@]}"; do
        if [ ! -d "$target_dir" ]; then
            echo "Warning: Directory '$target_dir' does not exist."
        else
            [ -d "$target_dir" ] && sudo rm -rf "$target_dir"
            echo "Directory '$target_dir' has been cleaned."
        fi
    done

    if [[ ! -d "${build_dir}" ]]; then
        mkdir -p "${build_dir}"
        echo "Directory ${build_dir} has been recreated."
    fi
}

# 执行 CMake 构建
function build_cmake() {
    # 启用测试
    if [[ "$build_target" == 'test' || "$build_target" == 'ut' || "$build_target" =~ _ut$ || "$build_target" == 'it' || "$build_target" =~ _it$ || "$build_target" == 'ubse_it_daemon' || "$build_target" == 'pt' ]]; then
        enable_test='ON'
        build_type='Debug'
    fi

    # IT 测试需要 UBSE_IT_TEST_MODE 编译宏，由 ENABLE_IT_TESTS 控制
    if [[ "$build_target" == 'it' || "$build_target" =~ _it$ || "$build_target" == 'ubse_it_daemon' ]]; then
        enable_it_tests='ON'
    fi

    # 根据构建类型选择不同构建目录
    build_dir="$PROJECT_ROOT_DIR/${BUILD_DIRS[$build_type]}"
    if [ -z "$build_dir" ]; then
        echo "Error: Invalid build type '$build_type'"
        exit 1
    fi

    # 清理目录
    if [[ "$build_target" == 'package' || "$enable_clean" == 'ON' ]]; then
        clean "$build_target"
    fi

    # 确保构建目录已创建
    [ ! -d "${build_dir}" ] && mkdir -p "${build_dir}"

    # ASAN 工具链探测：确保 -fsanitize=address 可编译链接
    if [[ "$enable_asan" == 'ON' ]]; then
        echo 'int main(){return 0;}' > "${build_dir}/asan_probe.c"
        if ! gcc -fsanitize=address -o "${build_dir}/asan_probe" "${build_dir}/asan_probe.c" 2>/dev/null; then
            log_info "ASAN toolchain check failed: cannot link -fsanitize=address."
            log_info "Install libasan matching your gcc version, e.g.: sudo dnf install libasan"
            echo_failure
            exit 1
        fi
        rm -f "${build_dir}/asan_probe" "${build_dir}/asan_probe.c"

        # 运行期 ASAN 行为：报告模式，不拦截。
        # verify_asan_link_order=0：IT daemon 的 preload stub 排在 libasan（DT_NEEDED）之前加载，
        # 关闭 link-order 校验以避免 daemon 启动 abort（libasan 本身不做 LD_PRELOAD，见下）。
        export ASAN_OPTIONS="detect_odr_violation=0:detect_leaks=1:abort_on_error=0:halt_on_error=0:exitcode=0:report_globals=0:malloc_fill_byte=0:free_fill_byte=0:log_path=${build_dir}/asan_logs/asan_log:verify_asan_link_order=0"
        rm -rf "${build_dir}/asan_logs"
        mkdir -p "${build_dir}/asan_logs"
        # ASAN 模式信号：node_launcher 据此对 IT daemon 子进程禁用 ASLR。
        # 背景：新内核（6.x，如 WSL2）默认 vm.mmap_rnd_bits=32，高熵 ASLR 与 gcc 12 libasan
        # 不兼容，daemon 等大体积 ASAN 二进制在 main 之前随机 SEGV（概率约 30-50%）。
        # 不要用它做 LD_PRELOAD：preloaded libasan 会重入 loader 导致崩溃（glibc 2.38 实测）。
        export UBSE_ASAN_LIBASAN="$(gcc -print-file-name=libasan.so)"
    fi

    log_info "***** start build_cmake *****"

    log_info "building target ${build_target}."

    if [[ "$generator" == 'Ninja' ]]; then
        force_colored_output='ON'
    fi
    KERNEL_VERSION=$(uname -r)
    if [[ ! -e "/lib/modules/${KERNEL_VERSION}/build" ]]; then
        # 运行内核无 devel 头文件时，直接扫描已存在的 build 目录。
        for kv in $(ls -1 /lib/modules 2>/dev/null | sort -rV); do
            if [[ -e "/lib/modules/${kv}/build" ]]; then
                KERNEL_VERSION="${kv}"
                log_info "WARNING: running kernel has no devel headers, fallback to ${kv}; the built bandbridge.ko will NOT load on this running kernel, it is only usable on a machine running kernel ${kv}"
                break
            fi
        done
        if [[ ! -e "/lib/modules/${KERNEL_VERSION}/build" ]]; then
            log_info "WARNING: no usable kernel devel headers (tried running kernel ${KERNEL_VERSION} and all /lib/modules entries), bandbridge ko build will be skipped. Install with: dnf install kernel-devel-${KERNEL_VERSION}"
        fi
    fi
    # CMake 配置
    export B_VERSION="${deploy_version}"
    export TRANS_PARAMS="${trans_params[@]}"
    local cmake_args=(
        --no-warn-unused-cli -S . -B "${build_dir}" -G "${generator}"
        -DCMAKE_BUILD_TYPE="${build_type}"
        -DCMAKE_CXX_STANDARD="${std}"
        -DBUILD_TESTS="${enable_test}"
        -DENABLE_FT="${enable_ft}"
        -DENABLE_IT_TESTS=${enable_it_tests} \
        -DENABLE_COVERAGE="${enable_coverage}"
        -DSKIP_RUN_TESTS="${skip_run_tests}"
        -DASAN_BUILD="${enable_asan}"
        -DENABLE_HTTP_SERVER="${enable_http_server}"
        -DFORCE_COLORED_OUTPUT="${force_colored_output}"
        -DBUILD_IN_CI="${build_in_ci}"
        -DB_VERSION="${deploy_version}"
        -DENABLE_UB="${enable_ub}"
        -DCMAKE_EXPORT_COMPILE_COMMANDS="${enable_pre_commit}"
        -DKERNEL_VERSION="${KERNEL_VERSION}"
    )
    [[ -n "${toolchain_file}" ]] && cmake_args+=(-DCMAKE_TOOLCHAIN_FILE="${toolchain_file}")
    cmake "${cmake_args[@]}"

    if [[ "$enable_pre_commit" == 'ON' ]]; then
        log_info "Pre-commit mode: only generating compile_commands.json, skipping build."
        return 0
    fi

    # 确保先构建 Debug 版本的所有代码，生成全面覆盖率报告
    if [[ "$enable_coverage" == 'ON' && "$build_type" == 'Debug' && "$build_target" != 'all' ]]; then
        cmake --build "${build_dir}" --target all -j "${jobs}"
    fi

    # CMake 构建
    # ASAN 报告模式下容忍用例失败：报告必须照常产出，失败码在报告生成后透传。
    # （否则 ERR trap 会因 cmake --build 非零直接终止脚本，报告永远不生成）
    local build_status=0
    if [[ "$enable_asan" == 'ON' ]]; then
        cmake --build "${build_dir}" --target "${build_target}" -j "${jobs}" || build_status=$?
    else
        cmake --build "${build_dir}" --target "${build_target}" -j "${jobs}"
    fi

    # 生成 ASAN 报告（无论用例成败）
    if [[ "$enable_asan" == 'ON' ]]; then
        bash "${PROJECT_ROOT_DIR}/scripts/asan_report.sh" "${build_dir}/asan_logs"
    fi

    if [[ "${build_status}" -ne 0 ]]; then
        return "${build_status}"
    fi

    # 生成覆盖率报告
    if [[ "$enable_coverage" == 'ON' ]]; then
        export COVERAGE_MODULE="$build_target"
        log_info "Coverage module: ${COVERAGE_MODULE}"
        # 检查是否存在 .gcda 文件
        if find "${build_dir}" -type f -name '*.gcda' -print -quit 2>/dev/null | grep -q .; then
            cmake --build "${build_dir}" --target coverage
        else
            echo "No .gcda files found. Skipping coverage report generation."
        fi
    fi

    local ret=$?
    if [ "$ret" -ne 0 ]; then
        log_info "build_cmake failed"
        echo_failure
        exit 1
    fi
}

echo $(date +"[%Y-%m-%d %H:%M]"): "$0" "$@"
START_TIME=$(date +%s.%N)

cd "${PROJECT_ROOT_DIR}"

parse_args "$@" # 解析脚本参数

if [[ "$build_target" == 'package' ]]; then
    if [[ "$build_type" == 'Debug' ]]; then
        bash "$PROJECT_ROOT_DIR"/scripts/rpm/package.sh -D
    else
        bash "$PROJECT_ROOT_DIR"/scripts/rpm/package.sh
    fi
    exit $?
fi

build_cmake     # 执行 CMake 构建

END_TIME=$(date +%s.%N)
EXEC_TIME=$(echo "scale=3; ($END_TIME - $START_TIME) / 1" | bc)
echo -e $(date +"[%Y-%m-%d %H:%M]"): "\033[32m" Build complated in "$EXEC_TIME"s '\033[0m'
