#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
XML_DIR="${1:-}"
shift 2>/dev/null || true

if [ $# -eq 0 ]; then
    echo "Usage: $0 <xml_dir> <binary>:<nodes> [<binary2>:<nodes2> ...]" >&2
    exit 1
fi

# 控制项（均可通过环境变量覆盖）
UBSE_IT_EXCLUDE="${UBSE_IT_EXCLUDE:-}"                     # 逗号分隔的二进制名片段，命中即排除
UBSE_IT_BUDGET="${UBSE_IT_BUDGET:-${UBSE_IT_JOBS:-17}}"    # 总并发节点预算（兼容旧名 UBSE_IT_JOBS）
UBSE_IT_FAIL_FAST="${UBSE_IT_FAIL_FAST:-0}"                # 1 = 首个失败后停止调度后续场景
UBSE_IT_FAIL_LINES="${UBSE_IT_FAIL_LINES:-40}"              # 失败场景打印多少行日志细节
UBSE_IT_FAIL_DETAIL_MAX="${UBSE_IT_FAIL_DETAIL_MAX:-5}"     # 最多给几个失败场景打印细节
UBSE_IT_KEEP_WORKDIR="${UBSE_IT_KEEP_WORKDIR:-0}"           # 1 = 保留通过场景的 workDir 到 coverage/it/workdirs

require_int()
{
    [[ "$2" =~ ^[0-9]+$ ]] && [ "$2" -ge "$3" ] && return 0
    echo "Invalid $1='$2' (expected an integer >= $3)" >&2
    exit 2
}

require_int UBSE_IT_BUDGET "$UBSE_IT_BUDGET" 1
require_int UBSE_IT_FAIL_FAST "$UBSE_IT_FAIL_FAST" 0
require_int UBSE_IT_FAIL_LINES "$UBSE_IT_FAIL_LINES" 0
require_int UBSE_IT_FAIL_DETAIL_MAX "$UBSE_IT_FAIL_DETAIL_MAX" 0
require_int UBSE_IT_KEEP_WORKDIR "$UBSE_IT_KEEP_WORKDIR" 0
if [ "$UBSE_IT_KEEP_WORKDIR" -gt 1 ]; then
    echo "Invalid UBSE_IT_KEEP_WORKDIR='$UBSE_IT_KEEP_WORKDIR' (expected 0 or 1)" >&2
    exit 2
fi
budget=$UBSE_IT_BUDGET

# ---- 过滤被排除的场景 ----
binaries=()
skipped=()
for entry in "$@"; do
    name=$(basename "${entry%:*}")
    skip=0
    for pat in ${UBSE_IT_EXCLUDE//,/ }; do
        if [[ "$name" == *"$pat"* ]]; then
            skip=1
            break
        fi
    done
    if [ "$skip" -eq 1 ]; then
        skipped+=("$name")
    else
        binaries+=("$entry")
    fi
done

total=${#binaries[@]}
if [ "$total" -eq 0 ]; then
    echo "No IT scenes to run (exclude='$UBSE_IT_EXCLUDE')." >&2
    exit 0
fi
if [ ${#skipped[@]} -gt 0 ]; then
    echo "Excluded scenes: ${skipped[*]}"
fi

# ---- 长任务优先排序（按用例数档位，先跑用例数多的档）----
# 场景条目格式为 "<二进制路径>:<节点数>"，节点数由 CMake 直传。
# 用例数直接问测试二进制（--gtest_list_tests），不依赖人工维护的预估值：
# 场景耗时主要由用例数决定，用例多的场景最先启动，避免最长场景排到队尾拖长墙钟。
# 读不到用例数时按 1 计；全部读不到即退化为按节点数排序。
scene_path()  { echo "${1%:*}"; }
scene_nodes()
{
    local n="${1##*:}"
    if [[ "$n" =~ ^[0-9]+$ ]] && [ "$n" -gt 0 ]; then
        echo "$n"
    else
        echo 1
    fi
}

scene_cases()
{
    local n
    n=$(timeout 10 "$(scene_path "$1")" --gtest_list_tests 2>/dev/null | grep -c '^  [^[:space:]#]' || true)
    if [[ "$n" =~ ^[0-9]+$ ]] && [ "$n" -gt 0 ]; then
        echo "$n"
    else
        echo 1
    fi
}

# 用例数每 30 个一档：档位 = ceil(用例数 / 30)。档位高的先跑，档内按节点数降序，
# 节点数相同再按用例数降序。用例数在运行时从测试二进制读出，不依赖人工维护的数值。
sort_tmp=$(mktemp)
for entry in "${binaries[@]}"; do
    nodes=$(scene_nodes "$entry")
    cases=$(scene_cases "$entry")
    if [ "$nodes" -ge 8 ]; then
        # 超大场景不参与用例分档：第一列标记 1，固定排在所有普通场景之前
        printf '%s\t%s\t%s\t%s\t%s\n' 1 0 "$nodes" "$cases" "$entry" >> "$sort_tmp"
    else
        printf '%s\t%s\t%s\t%s\t%s\n' 0 $(( (cases + 29) / 30 )) "$nodes" "$cases" "$entry" >> "$sort_tmp"
    fi
done
mapfile -t binaries < <(sort -rn -k1,1 -k2,2 -k3,3 -k4,4 "$sort_tmp" | cut -f5-)
rm -f "$sort_tmp"

# 场景按资源类别分池：4=超大（8 节点及以上），3=重场景（3-7 节点），2=2 节点，1=1 节点
scene_class_of()
{
    if [ "$1" -ge 8 ]; then
        echo 4
    elif [ "$1" -ge 3 ]; then
        echo 3
    else
        echo "$1"
    fi
}

# 按排序结果预计算，调度循环里不再反复解析条目；顺带拦住节点数超过预算的场景，
# 它永远启动不了，会卡死补位循环
entry_path=()
entry_name=()
entry_nodes=()
entry_class=()
for ((i = 0; i < total; i++)); do
    entry_path[$i]=$(scene_path "${binaries[$i]}")
    entry_name[$i]=$(basename "${entry_path[$i]}")
    entry_nodes[$i]=$(scene_nodes "${binaries[$i]}")
    if [ "${entry_nodes[$i]}" -gt "$budget" ]; then
        echo "Scene ${entry_name[$i]} needs ${entry_nodes[$i]} nodes, budget is ${budget}" >&2
        exit 2
    fi
    entry_class[$i]=$(scene_class_of "${entry_nodes[$i]}")
done

# ---- 清理上一次运行产物 ----
rm -rf "${XML_DIR:-/tmp}/logs" "${XML_DIR:-/tmp}/artifacts" "${XML_DIR:-/tmp}/workdirs"
rm -f  "${XML_DIR:-/tmp}/report.json" "${XML_DIR:-/tmp}"/ubs-engine_*_it.xml 2>/dev/null || true

LOG_DIR="${XML_DIR:-/tmp}/logs"
RC_DIR="${LOG_DIR}/.rc"
mkdir -p "$LOG_DIR" "$RC_DIR"

# ---- 节点地址池 ----
# 并发场景的节点地址统一落在 127.0.0.0/24，与 lo 的 127.0.0.1/8 同网段，
# 非特权容器也能直接 bind，不需要 ip addr。每个节点单独领一个地址，
# 场景结束后回收，供后续场景复用；池大小等于节点预算。
IP_BASE_START=2   # 127.0.0.1 留给系统
addr_used=()
for ((i = 0; i < budget; i++)); do addr_used[$i]=0; done

# 领取 nodes 个地址，结果写入 ALLOC_ADDRS（空格分隔的槽位下标）。
# 逐个领取而非连续段：并发场景的节点数不同，连续段会产生碎片导致分配失败。
ALLOC_ADDRS=""
alloc_node_ips()
{
    local nodes=$1 i count=0
    ALLOC_ADDRS=""
    for ((i = 0; i < budget && count < nodes; i++)); do
        if [ "${addr_used[$i]}" -eq 0 ]; then
            addr_used[$i]=1
            ALLOC_ADDRS+="$i "
            count=$((count + 1))
        fi
    done
    [ "$count" -eq "$nodes" ]
}

release_node_ips()
{
    local idx
    for idx in $1; do addr_used[$idx]=0; done
}

# 启动前做一次全局清理：清掉上次运行残留的 daemon/launcher 与故障注入共享内存，
# 避免孤儿进程占用本次场景网段的端口。串行场景内部仍按各自网段做增量清理。
bash "$SCRIPT_DIR/it_clean_env.sh" -q || true

START_NS=$(date +%s%N)

# 启动单个场景：seg 是场景索引（workDir 与共享内存的作用域），
# 节点地址从池中按节点数领取。
launch_one()
{
    local seg=$1
    local name=${entry_name[$seg]} nodes=${entry_nodes[$seg]}
    local gtest_args="" ip_list="" idx
    [ -n "$XML_DIR" ] && gtest_args="--gtest_output=xml:${XML_DIR}/${name}.xml"

    if ! alloc_node_ips "$nodes"; then
        echo "No address slot for scene ${name} (${nodes} nodes, budget=${budget})" >&2
        echo "1" > "$RC_DIR/$seg.rc"
        return
    fi
    for idx in $ALLOC_ADDRS; do
        ip_list+="127.0.0.$((IP_BASE_START + idx)),"
    done
    ip_list=${ip_list%,}
    scene_addrs[$seg]="$ALLOC_ADDRS"

    # 子进程完成时把退出码写入 RC_DIR/<seg>.rc，作为完成的信号。
    # 子 shell 关闭 errexit：失败场景的 rc 文件仍要写入，否则主循环等不到完成信号。
    # 先写临时文件再 rename：直接 > 目标文件会先截断，主循环轮询时可能读到
    # 空文件，把成功场景误判成失败。
    ( set +e
      UBSE_IT_IP_SEGMENT="$seg" UBSE_IT_NODE_IPS="$ip_list" \
        "$SCRIPT_DIR/run_it_test.sh" "${entry_path[$seg]}" $gtest_args \
        > "$LOG_DIR/${name}.log" 2>&1
      rc=$?
      echo "$rc" > "$RC_DIR/$seg.rc.tmp"
      mv -f "$RC_DIR/$seg.rc.tmp" "$RC_DIR/$seg.rc" ) &
}

# 每个池最多同时运行的场景数（下标即类别）：超大 2、重场景 3、2 节点 2、1 节点 1
CLASS_CAP=(0 1 2 3 2)

# 调度状态：已占用节点数、正在运行的场景数、各类等待中的场景数
used_nodes=0
running_total=0
class_running=(0 0 0 0 0)
class_waiting=(0 0 0 0 0)
for ((i = 0; i < total; i++)); do
    cls=${entry_class[$i]}
    class_waiting[$cls]=$(( ${class_waiting[$cls]} + 1 ))
done

# 能否再启动 seg：总节点数不超 budget，且该池还有名额；
# 名额用完时，只有其他类别都没有等待场景才允许继续占（跑完的类别把名额让出来）
can_launch()
{
    local seg=$1 nodes=${entry_nodes[$1]} cls=${entry_class[$1]} other
    [ $((used_nodes + nodes)) -le "$budget" ] || return 1

    [ "$running_total" -eq 0 ] && return 0
    [ "${class_running[$cls]}" -lt "${CLASS_CAP[$cls]}" ] && return 0

    for other in 1 2 3 4; do
        [ "$other" = "$cls" ] && continue
        [ "${class_waiting[$other]}" -gt 0 ] && return 1
    done
    return 0
}

# 流水线调度（跳跃式补位）：active 保存已启动未完成的 seg。
active=()
started=()
scene_addrs=()
for ((i = 0; i < total; i++)); do started[$i]=0; done
launched=0
abort=0

start_scene()
{
    local seg=$1 cls=${entry_class[$1]}
    launch_one "$seg"
    active+=("$seg")
    started[$seg]=1
    launched=$((launched + 1))
    used_nodes=$((used_nodes + entry_nodes[seg]))
    running_total=$((running_total + 1))
    class_running[$cls]=$(( ${class_running[$cls]} + 1 ))
    class_waiting[$cls]=$(( ${class_waiting[$cls]} - 1 ))
}

fill_slots()
{
    local s big=-1 big_nodes=0
    # 节点数最多的等待场景只要放得下就先启动：它要一次凑齐最多节点，
    # 若只按优先级补位，空出的额度会先被更小的场景占走，大场景被拖到尾声。
    for ((s = 0; s < total; s++)); do
        [ "${started[$s]}" -eq 1 ] && continue
        if [ "${entry_nodes[$s]}" -gt "$big_nodes" ]; then
            big=$s
            big_nodes=${entry_nodes[$s]}
        fi
    done
    if [ "$big" -ge 0 ] && can_launch "$big"; then
        start_scene "$big"
    fi
    for ((s = 0; s < total; s++)); do
        [ "${started[$s]}" -eq 1 ] && continue
        if can_launch "$s"; then
            start_scene "$s"
        fi
    done
}

has_pending()
{
    [ "${#active[@]}" -gt 0 ] || { [ "$abort" = "0" ] && [ "$launched" -lt "$total" ]; }
}

fill_slots

while has_pending; do
    remaining=()
    for seg in ${active[@]+"${active[@]}"}; do
        if [ -f "$RC_DIR/$seg.rc" ]; then
            if [ "$(cat "$RC_DIR/$seg.rc")" != "0" ] && [ "$UBSE_IT_FAIL_FAST" = "1" ]; then
                abort=1
            fi
            [ -n "${scene_addrs[$seg]:-}" ] && release_node_ips "${scene_addrs[$seg]}"
            used_nodes=$((used_nodes - entry_nodes[seg]))
            running_total=$((running_total - 1))
            cls=${entry_class[$seg]}
            class_running[$cls]=$(( ${class_running[$cls]} - 1 ))
        else
            remaining+=("$seg")
        fi
    done
    active=(${remaining[@]+"${remaining[@]}"})

    # fail-fast 触发后不再启动新场景，已运行的会正常跑完并清理
    [ "$abort" = "0" ] && fill_slots
    [ "${#active[@]}" -gt 0 ] && sleep 0.5
done

# ---- 汇总结果 ----
END_NS=$(date +%s%N)
WALL_MS=$(( (END_NS - START_NS) / 1000000 ))

passed=0
failed=()
not_run=()
status=()
for ((seg = 0; seg < total; seg++)); do
    if [ ! -f "$RC_DIR/$seg.rc" ]; then
        status[$seg]=not_run
        not_run+=("${entry_name[$seg]}")
    elif [ "$(cat "$RC_DIR/$seg.rc")" = "0" ]; then
        status[$seg]=passed
        passed=$((passed + 1))
    else
        status[$seg]=failed
        failed+=("${entry_name[$seg]}")
    fi
done

echo ""
echo "=== IT Summary: ${passed} passed, ${#failed[@]} failed, ${#not_run[@]} not run ==="
echo "=== Wall-clock total time: ${WALL_MS}ms (concurrent, budget=${budget}) ==="

if [ ${#failed[@]} -gt 0 ]; then
    echo "Failed:"
    detail_index=0
    for t in "${failed[@]}"; do
        echo "  - $t  (log: ${LOG_DIR}/${t}.log)"
        # 并发模式下场景输出都写在日志里，这里把断言现场直接打到终端。
        # 断言现场优先：Failure 前后几行；SetUpTestSuite 失败没有 Failure，
        # 退到失败套件标记，再退到日志尾部。head 截断会让上游收到 SIGPIPE，
        # pipefail 下赋值会失败，所以统一吞掉退出码。
        if [ "$detail_index" -lt "$UBSE_IT_FAIL_DETAIL_MAX" ] && [ -f "${LOG_DIR}/${t}.log" ]; then
            detail=$(sed -n '/--- Full output/,$p' "${LOG_DIR}/${t}.log" 2>/dev/null |
                grep -a -B2 -A6 ': Failure' | head -n "$UBSE_IT_FAIL_LINES" || true)
            if [ -z "$detail" ]; then
                detail=$(sed -n '/--- Full output/,$p' "${LOG_DIR}/${t}.log" 2>/dev/null |
                    grep -a -B2 -A6 'FAILED TEST SUITE\|SetUpTestSuite' | head -n "$UBSE_IT_FAIL_LINES" || true)
            fi
            [ -z "$detail" ] && detail=$(tail -n "$UBSE_IT_FAIL_LINES" "${LOG_DIR}/${t}.log" 2>/dev/null || true)
            [ -n "$detail" ] && printf '%s\n' "$detail" | sed 's/^/    | /'
        fi
        detail_index=$((detail_index + 1))
    done
fi
if [ ${#not_run[@]} -gt 0 ]; then
    echo "Not run (fail-fast):"
    for t in "${not_run[@]}"; do
        echo "  - $t"
    done
fi

wait 2>/dev/null || true

# ---- 生成结构化报告 report.json ----
report_file="${XML_DIR:-/tmp}/report.json"
branch=$(git -C "$SCRIPT_DIR/.." rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)

{
    echo '{'
    echo "  \"timestamp\": \"$(date -Iseconds)\","
    echo "  \"branch\": \"$branch\","
    echo "  \"config\": {\"budget\": $budget, \"fail_fast\": $UBSE_IT_FAIL_FAST, \"exclude\": \"$UBSE_IT_EXCLUDE\"},"
    echo "  \"summary\": {"
    echo "    \"scenes_total\": $total,"
    echo "    \"scenes_passed\": $passed,"
    echo "    \"scenes_failed\": ${#failed[@]},"
    echo "    \"scenes_not_run\": ${#not_run[@]},"
    echo "    \"wall_clock_ms\": $WALL_MS"
    echo "  },"
    echo "  \"scenes\": ["
    for ((seg = 0; seg < total; seg++)); do
        comma=""
        [ "$seg" -lt $((total - 1)) ] && comma=","
        echo "    {\"name\": \"${entry_name[$seg]}\", \"nodes\": ${entry_nodes[$seg]}, \"status\": \"${status[$seg]}\"}$comma"
    done
    echo "  ],"
    echo "  \"failures\": ["
    for ((i = 0; i < ${#failed[@]}; i++)); do
        comma=""
        [ "$i" -lt $(( ${#failed[@]} - 1 )) ] && comma=","
        echo "    {\"name\": \"${failed[$i]}\", \"log\": \"${LOG_DIR}/${failed[$i]}.log\"}$comma"
    done
    echo "  ]"
    echo '}'
} > "$report_file"
echo "Report: $report_file"

# ---- 归档并清理场景 workDir ----
# 失败场景整目录进 artifacts；通过场景按 UBSE_IT_KEEP_WORKDIR 决定是否保留。
artifact_dir="${XML_DIR:-/tmp}/artifacts"
workdir_archive="${XML_DIR:-/tmp}/workdirs"
ts=$(date +%Y%m%d_%H%M%S)
for ((seg = 0; seg < total; seg++)); do
    src_dir="/tmp/ubs_engine_it_seg${seg}"
    name="${entry_name[$seg]}"
    if [ "${status[$seg]}" = "failed" ]; then
        dest="$artifact_dir/${name}_${ts}"
        mkdir -p "$dest"
        [ -f "$LOG_DIR/${name}.log" ] && cp "$LOG_DIR/${name}.log" "$dest/console.log"
        if [ -n "$XML_DIR" ] && [ -f "$XML_DIR/${name}.xml" ]; then
            cp "$XML_DIR/${name}.xml" "$dest/gtest.xml"
        fi
        if [ -d "$src_dir" ]; then
            mkdir -p "$dest/workdir"
            cp -r "$src_dir/." "$dest/workdir/" 2>/dev/null || true
        fi
    elif [ "$UBSE_IT_KEEP_WORKDIR" = "1" ] && [ -d "$src_dir" ]; then
        dest="$workdir_archive/${name}"
        rm -rf "$dest"
        mkdir -p "$dest"
        cp -a "$src_dir/." "$dest/" 2>/dev/null || true
    fi
    rm -rf "$src_dir"
done
if [ ${#failed[@]} -gt 0 ]; then
    echo "Artifacts: $artifact_dir"
fi
if [ "$UBSE_IT_KEEP_WORKDIR" = "1" ]; then
    echo "Workdirs: $workdir_archive"
fi

if [ ${#failed[@]} -gt 0 ] || [ "$abort" = "1" ]; then
    exit 1
fi
exit 0
