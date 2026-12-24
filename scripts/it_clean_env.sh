#!/bin/bash
# it_clean_env.sh — IT 环境清理：清除残留 IT daemon/launcher 进程并检查节点端口占用
#
# 背景：测试进程异常退出（崩溃、超时 kill、Ctrl-C）时 TearDownTestSuite 不会执行，
# ubse_it_daemon 成为孤儿进程（PPID=1）并持续占用节点 IP 的 1901 端口
# （UbseMasterRpcServer/选举端口）。后续多节点场景将全部在 SetUpTestSuite 阶段
# bind 失败，症状：Create engine UbseMasterRpcServer failed / 双 master / 节点互相不可见。
# run_it_test.sh 在每个场景二进制运行前后自动调用本脚本。
#
# 并发模式：run_all_it_tests.sh 为每个场景注入 UBSE_IT_IP_SEGMENT 时，本脚本只清理
# 该场景作用域内的进程、共享内存与端口，避免清掉其它正在并发运行的场景。
#
# 用法：
#   scripts/it_clean_env.sh          # 手动清理（环境干净时也输出状态行）
#   scripts/it_clean_env.sh -q       # 静默模式（环境干净时无输出，供自动挂钩使用）
#
# 退出码恒为 0（仅告警不阻断：单节点场景不依赖 1901，不应因端口被占而全量终止）。
set -u

QUIET=0
[ "${1:-}" = "-q" ] && QUIET=1

# 并发作用域：由调度脚本按场景注入，未设置即为串行模式
SEGMENT="${UBSE_IT_IP_SEGMENT:-}"
NODE_IPS="${UBSE_IT_NODE_IPS:-}"

# 节点选举/RPC 端口，对应 test/IT/stubs/ubse_interface_preload.cpp 的 ELECTION_TCP_PORT。
CLEAN_PORTS="${UBSE_IT_CLEAN_PORTS:-1901}"
GRACE_SECS=2

log()  { [ "$QUIET" -eq 1 ] || echo "[it-clean] $*"; }
warn() { echo "[it-clean][WARN] $*" >&2; }

# 读取进程的并发作用域（daemon 由测试进程 fork/exec 而来，继承该环境变量）
proc_segment() {
    local pid=$1
    tr '\0' '\n' < "/proc/${pid}/environ" 2>/dev/null | sed -n 's/^UBSE_IT_IP_SEGMENT=//p' | head -1
}

# 注意：comm 名上限 15 字符，ubse_it_node_launcher 被内核截断为 ubse_it_node_la，
# 须用恰好 15 字符的前缀匹配；部分 procps 版本的 pgrep 不支持多 pattern。
collect_pids() {
    local pid
    for pid in $(pgrep -x ubse_it_daemon 2>/dev/null) $(pgrep 'ubse_it_node_la' 2>/dev/null); do
        if [ -z "$SEGMENT" ] || [ "$(proc_segment "$pid")" = "$SEGMENT" ]; then
            echo "$pid"
        fi
    done
}

# 1. 先 SIGTERM 优雅终止（daemon 正常走清理路径）
pids=$(collect_pids)
if [ -n "$pids" ]; then
    log "SIGTERM 残留 IT 进程: $(echo "$pids" | tr '\n' ' ')"
    kill $pids 2>/dev/null || true
    i=0
    while [ $i -lt $((GRACE_SECS * 10)) ] && [ -n "$(collect_pids)" ]; do
        sleep 0.1
        i=$((i + 1))
    done
fi

# 2. 仍存活的 SIGKILL 强杀
pids=$(collect_pids)
if [ -n "$pids" ]; then
    log "SIGKILL 强杀: $(echo "$pids" | tr '\n' ' ')"
    kill -9 $pids 2>/dev/null || true
    sleep 0.5
fi

# 3. 强杀后仍在属异常（D 状态/权限），明确告警
if [ -n "$(collect_pids)" ]; then
    warn "以下 IT 进程无法终止，多节点场景可能失败："
    collect_pids | while read -r pid; do
        warn "  pid=$pid $(cat /proc/$pid/comm 2>/dev/null || echo '?') $(cat /proc/$pid/status 2>/dev/null | grep '^State:' || true)"
    done
else
    # 异常退出会留下故障注入共享内存；跨用户重跑时 O_CREAT 可能被拒绝。
    # 仅在 IT 进程全部退出后清理本框架的数字节点对象；并发模式只清本作用域。
    if [ -n "$SEGMENT" ]; then
        shm_pattern='^/dev/shm/(obmm|com)_stub_s'"${SEGMENT}"'_[0-9]+$'
    else
        shm_pattern='^/dev/shm/(obmm|com)_stub_[0-9]+$'
    fi
    for shm in /dev/shm/obmm_stub_* /dev/shm/com_stub_*; do
        [ -e "$shm" ] || continue
        [[ "$shm" =~ $shm_pattern ]] || continue
        rm -f -- "$shm" || warn "无法清理故障注入共享内存: $shm"
    done
fi

# 4. 端口占用检查：被非 IT 进程持有则提前告警（避免事后神秘的全 suite 失败）。
#    并发模式只看本场景网段，其它场景占用各自网段属正常现象。
if command -v ss >/dev/null 2>&1; then
    for port in $CLEAN_PORTS; do
        listeners=""
        if [ -n "$NODE_IPS" ]; then
            # 并发模式只看本场景领取的地址
            for addr in ${NODE_IPS//,/ }; do
                hit=$(ss -tlnpH 2>/dev/null | awk -v a="${addr}:${port}" 'index($4, a) > 0')
                [ -n "$hit" ] && listeners+="$hit"$'\n'
            done
        else
            listeners=$(ss -tlnpH 2>/dev/null | awk -v p=":$port" '$4 ~ p"$"')
        fi
        if [ -n "$listeners" ]; then
            warn "端口 $port 仍被占用，对应节点 IP 的集群将 bind 失败："
            echo "$listeners" | while read -r line; do warn "  $line"; done
            warn "若非 IT 进程持有，请手动处理（多节点场景会全挂）。"
        fi
    done
elif command -v netstat >/dev/null 2>&1; then
    for port in $CLEAN_PORTS; do
        if netstat -tlnp 2>/dev/null | awk -v p=":$port" '$4 ~ p"$"' | grep -q .; then
            warn "端口 $port 仍被占用（ss 不可用，netstat 检测），多节点场景可能失败。"
        fi
    done
fi

[ "$QUIET" -eq 1 ] || echo "[it-clean] 环境已清理"
exit 0
