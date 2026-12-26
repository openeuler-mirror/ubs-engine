/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

/*
 * LD_PRELOAD stub library for IT testing.
 *
 * Only contains libc function overrides that LD_PRELOAD CAN intercept
 * (shared library symbols). Class method overrides for static libraries
 * do NOT work via LD_PRELOAD and are handled with IT-only link-time mocks
 * in ubse_it_daemon.
 *
 * Current overrides:
 *   getgrnam("ubm_nuds") -> return fake group (bypass group lookup)
 *   getpwuid/getpwuid_r  -> return fake "ubse" user for IT peer permission checks
 *   connect(2) to election TCP peers -> bind source to this IT node IP first
 *   connect(2) to LCNE fixed UDS -> redirect to this IT node's mock LCNE UDS
 *   /var/run/ubse access -> redirect to this IT node runtime directory
 *   /etc/ubse access -> redirect to this IT node config directory
 *   /var/log/ubse access -> redirect to this IT node log directory (UBSE_IT_LOG_PATH)
 *     (opendir, lstat, stat, fopen, realpath, access)
 *   /var/lib/ubse/cert and /var/lib/ubse/lcne_cert -> redirect to this IT
 *     node's cert dirs (UBSE_IT_CERT_DIR / UBSE_IT_LCNE_CERT_DIR), so
 *     non-privileged runs see per-node certificates without bind-mounts
 *   /usr/lib64/ubse_plugin -> redirect to this IT node's plugin dir
 *     (UBSE_IT_PLUGIN_DIR); opendir/stat chain + dlopen interception, so
 *     the daemon discovers and dlopes controller plugins without bind-mounts
 *   /sys/devices/system/node/* -> redirect to UBSE_IT_SYSFS_DIR sysfs tree
 *   /sys/devices/system/cpu/*  -> redirect to UBSE_IT_SYSFS_DIR sysfs tree
 *   /sys/kernel/obmm_mempool/* -> redirect to UBSE_IT_SYSFS_DIR sysfs tree
 *   /proc/net/fib_trie         -> redirect to UBSE_IT_SYSFS_DIR sysfs tree
 *   /proc/<pid>/numa_maps      -> redirect to UBSE_IT_SYSFS_DIR sysfs tree
 *     so tests can fake the addr-borrow pid->numa lookup
 */

#include <arpa/inet.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pwd.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <string>

namespace {
constexpr uint16_t ELECTION_TCP_PORT = 1901;
constexpr const char* UBSE_DEFAULT_CONF_DIR = "/etc/ubse";
constexpr const char* UBSE_DEFAULT_LCNE_UDS_PATH = "/run/ubm/socket/ubm_nuds/restconf.sock";
constexpr const char* UBSE_DEFAULT_RUNTIME_DIR = "/var/run/ubse";
constexpr const char* UBSE_DEFAULT_LOG_DIR = "/var/log/ubse";
constexpr const char* UBSE_IT_UDS_SOCKET_PATH_ENV = "UBSE_IT_UDS_SOCKET_PATH";
constexpr const char* UBSE_IT_AUTH_USER = "ubse";
constexpr const char* UBSE_OBMM_DEV_PREFIX = "/dev/obmm_shmdev";
constexpr const char* UBSE_DEFAULT_CERT_DIR = "/var/lib/ubse/cert";
constexpr const char* UBSE_DEFAULT_LCNE_CERT_DIR = "/var/lib/ubse/lcne_cert";
constexpr const char* UBSE_DEFAULT_PLUGIN_DIR = "/usr/lib64/ubse_plugin";
constexpr const char* UBSE_IT_CERT_DIR_ENV = "UBSE_IT_CERT_DIR";
constexpr const char* UBSE_IT_LCNE_CERT_DIR_ENV = "UBSE_IT_LCNE_CERT_DIR";
constexpr const char* UBSE_IT_PLUGIN_DIR_ENV = "UBSE_IT_PLUGIN_DIR";

// Early-init guard.
//
// When the IT daemon runs under ASAN, libasan calls libc functions (e.g.
// mkdir) during ITS OWN initialization.  Because libasan is preloaded first,
// this happens BEFORE this library's constructor runs — i.e. while the
// dynamic loader is still initializing.  In that window getenv()/std::string
// are not safe to use (they can fault reading the loader's env area), so the
// stubs below forward directly to the real libc function without any path
// redirection until g_runtimeReady is set.
static volatile bool g_runtimeReady = false;
__attribute__((constructor)) static void MarkPreloadRuntimeReady()
{
    g_runtimeReady = true;
}

bool IsObmmDevicePath(const char* path)
{
    if (path == nullptr) {
        return false;
    }
    return strncmp(path, UBSE_OBMM_DEV_PREFIX, strlen(UBSE_OBMM_DEV_PREFIX)) == 0;
}

bool CsvContainsIp(const char* csv, in_addr_t ip)
{
    if (csv == nullptr || csv[0] == '\0') {
        return false;
    }
    std::string values(csv);
    size_t start = 0;
    while (start <= values.size()) {
        size_t end = values.find(',', start);
        std::string item = values.substr(start, end == std::string::npos ? std::string::npos : end - start);
        in_addr parsed{};
        if (inet_pton(AF_INET, item.c_str(), &parsed) == 1 && parsed.s_addr == ip) {
            return true;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return false;
}

void BindElectionTcpSourceIfNeeded(int fd, const struct sockaddr* addr, socklen_t addrlen)
{
    if (addr == nullptr || addrlen < static_cast<socklen_t>(sizeof(sockaddr_in)) || addr->sa_family != AF_INET) {
        return;
    }

    const auto* target = reinterpret_cast<const sockaddr_in*>(addr);
    if (ntohs(target->sin_port) != ELECTION_TCP_PORT ||
        !CsvContainsIp(getenv("UBSE_IT_CLUSTER_IPS"), target->sin_addr.s_addr)) {
        return;
    }

    const char* localIp = getenv("UBSE_IT_NODE_IP");
    if (localIp == nullptr || localIp[0] == '\0') {
        return;
    }

    sockaddr_in current{};
    socklen_t currentLen = sizeof(current);
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&current), &currentLen) == 0 && current.sin_family == AF_INET &&
        current.sin_port != 0) {
        return;
    }

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = 0;
    if (inet_pton(AF_INET, localIp, &local.sin_addr) != 1) {
        return;
    }

    int savedErrno = errno;
    if (bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        errno = savedErrno;
        return;
    }
    errno = savedErrno;
}

std::string GetParentDir(const std::string& path)
{
    size_t lastSlash = path.find_last_of('/');
    if (lastSlash == std::string::npos || lastSlash == 0) {
        return "/";
    }
    return path.substr(0, lastSlash);
}

std::string GetItUbseUdsSocketPath()
{
    const char* redirectedPath = getenv(UBSE_IT_UDS_SOCKET_PATH_ENV);
    if (redirectedPath == nullptr || redirectedPath[0] == '\0') {
        redirectedPath = getenv("UBSE_UDS_ADDRESS");
    }
    if (redirectedPath == nullptr || redirectedPath[0] == '\0') {
        return "";
    }
    return redirectedPath;
}

std::string RedirectUbseRuntimePath(const char* path)
{
    if (path == nullptr) {
        return "";
    }

    std::string udsSocketPath = GetItUbseUdsSocketPath();
    if (udsSocketPath.empty()) {
        return path;
    }

    std::string runtimeDir = GetParentDir(udsSocketPath);
    std::string original(path);
    if (original == UBSE_DEFAULT_RUNTIME_DIR) {
        return runtimeDir;
    }

    std::string runtimePrefix = std::string(UBSE_DEFAULT_RUNTIME_DIR) + "/";
    if (original.rfind(runtimePrefix, 0) == 0) {
        return runtimeDir + original.substr(strlen(UBSE_DEFAULT_RUNTIME_DIR));
    }
    return original;
}

bool FillRedirectedUdsAddr(const std::string& redirectedPath, sockaddr_un& redirected, socklen_t& redirectedLen)
{
    if (redirectedPath.empty()) {
        return false;
    }
    if (redirectedPath.size() >= sizeof(redirected.sun_path)) {
        errno = ENAMETOOLONG;
        return false;
    }

    memset(&redirected, 0, sizeof(redirected));
    redirected.sun_family = AF_UNIX;
    memcpy(redirected.sun_path, redirectedPath.c_str(), redirectedPath.size() + 1);
    redirectedLen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + redirectedPath.size() + 1);
    return true;
}

bool BuildRedirectedUdsAddr(const struct sockaddr* addr, socklen_t addrlen, const std::string& redirectedPath,
                            sockaddr_un& redirected, socklen_t& redirectedLen)
{
    if (addr == nullptr || addrlen < static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1) ||
        addr->sa_family != AF_UNIX) {
        return false;
    }

    const auto* udsAddr = reinterpret_cast<const sockaddr_un*>(addr);
    if (udsAddr->sun_path[0] == '\0') {
        return false;
    }

    return FillRedirectedUdsAddr(redirectedPath, redirected, redirectedLen);
}

bool BuildRedirectedLcneUdsAddr(const struct sockaddr* addr, socklen_t addrlen, sockaddr_un& redirected,
                                socklen_t& redirectedLen)
{
    if (addr == nullptr || addrlen < static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1) ||
        addr->sa_family != AF_UNIX) {
        return false;
    }

    const auto* udsAddr = reinterpret_cast<const sockaddr_un*>(addr);
    if (udsAddr->sun_path[0] == '\0') {
        return false;
    }

    std::string originalPath(udsAddr->sun_path, strnlen(udsAddr->sun_path, sizeof(udsAddr->sun_path)));
    if (originalPath != UBSE_DEFAULT_LCNE_UDS_PATH) {
        return false;
    }

    const char* redirectedPath = getenv("UBSE_IT_LCNE_UDS_PATH");
    if (redirectedPath == nullptr || redirectedPath[0] == '\0') {
        return false;
    }
    return FillRedirectedUdsAddr(redirectedPath, redirected, redirectedLen);
}

bool BuildRedirectedUbseUdsAddr(const struct sockaddr* addr, socklen_t addrlen, sockaddr_un& redirected,
                                socklen_t& redirectedLen)
{
    if (addr == nullptr || addrlen < static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1) ||
        addr->sa_family != AF_UNIX) {
        return false;
    }

    const auto* udsAddr = reinterpret_cast<const sockaddr_un*>(addr);
    if (udsAddr->sun_path[0] == '\0') {
        return false;
    }

    std::string originalPath(udsAddr->sun_path, strnlen(udsAddr->sun_path, sizeof(udsAddr->sun_path)));
    std::string redirectedPath = RedirectUbseRuntimePath(originalPath.c_str());
    if (redirectedPath == originalPath) {
        return false;
    }
    return BuildRedirectedUdsAddr(addr, addrlen, redirectedPath, redirected, redirectedLen);
}

std::string RedirectUbseConfPath(const char* path)
{
    if (path == nullptr) {
        return "";
    }

    const char* itConfDir = getenv("UBSE_IT_CONF_DIR");
    if (itConfDir == nullptr || itConfDir[0] == '\0') {
        return path;
    }

    std::string original(path);
    // Redirect /etc/ubse paths to the IT workDir directly.
    // Combined with fopen/realpath interception, Init("/etc/ubse") can
    // find and read the IT-generated ubse.conf in workDir, eliminating
    // the need for a separate -f <workDir> config pass.
    std::string confDir(itConfDir);
    if (original == UBSE_DEFAULT_CONF_DIR) {
        return confDir;
    }
    if (original.rfind(std::string(UBSE_DEFAULT_CONF_DIR) + "/", 0) == 0) {
        return confDir + original.substr(strlen(UBSE_DEFAULT_CONF_DIR));
    }
    return original;
}

// Cert paths are hardcoded in the daemon (/var/lib/ubse/cert for com-engine
// TLS, /var/lib/ubse/lcne_cert for http/vsock). In privileged runs the
// launcher bind-mounts per-node cert dirs; in non-privileged runs this
// redirection maps them onto the per-node workDir copies instead.
std::string RedirectUbseCertPath(const char* path)
{
    if (path == nullptr) {
        return "";
    }
    std::string original(path);

    const char* certDir = getenv(UBSE_IT_CERT_DIR_ENV);
    if (certDir != nullptr && certDir[0] != '\0') {
        if (original == UBSE_DEFAULT_CERT_DIR) {
            return certDir;
        }
        if (original.rfind(std::string(UBSE_DEFAULT_CERT_DIR) + "/", 0) == 0) {
            return certDir + original.substr(strlen(UBSE_DEFAULT_CERT_DIR));
        }
    }

    const char* lcneCertDir = getenv(UBSE_IT_LCNE_CERT_DIR_ENV);
    if (lcneCertDir != nullptr && lcneCertDir[0] != '\0') {
        if (original == UBSE_DEFAULT_LCNE_CERT_DIR) {
            return lcneCertDir;
        }
        if (original.rfind(std::string(UBSE_DEFAULT_LCNE_CERT_DIR) + "/", 0) == 0) {
            return lcneCertDir + original.substr(strlen(UBSE_DEFAULT_LCNE_CERT_DIR));
        }
    }
    return original;
}

// 插件目录重定向：daemon 按生产路径 /usr/lib64/ubse_plugin 扫描并 dlopen
// 控制器插件（UbsePluginLoader::DiscoverAndLoad）。特权环境下 node_launcher
// 通过 bind mount 把 workdir/plugin 映射到该路径；受限容器（无 CAP_SYS_ADMIN，
// unshare/mount 均失败）下挂载不可用，这里通过 UBSE_IT_PLUGIN_DIR（由
// node_process_manager 注入，= <workDir>/plugin）在 opendir/stat 等路径入口
// 以及 dlopen 处重定向，使 daemon 在无挂载场景也能发现并加载控制器插件。
// 与 cert 目录重定向同款模式。
std::string RedirectUbsePluginPath(const char* path)
{
    if (path == nullptr) {
        return "";
    }
    const char* pluginDir = getenv(UBSE_IT_PLUGIN_DIR_ENV);
    if (pluginDir == nullptr || pluginDir[0] == '\0') {
        return path;
    }
    std::string original(path);
    if (original == UBSE_DEFAULT_PLUGIN_DIR) {
        return pluginDir;
    }
    if (original.rfind(std::string(UBSE_DEFAULT_PLUGIN_DIR) + "/", 0) == 0) {
        return pluginDir + original.substr(strlen(UBSE_DEFAULT_PLUGIN_DIR));
    }
    return original;
}

// 日志路径重定向：daemon 日志模块按生产路径 /var/log/ubse 初始化。
// 特权环境下 node_launcher 通过 bind mount 把 workdir/log 映射到 /var/log/ubse；
// 受限容器（无 CAP_SYS_ADMIN，unshare/mount 均失败）下挂载不可用，这里通过
// UBSE_IT_LOG_PATH（由 node_process_manager 注入，= <workDir>/log）在
// realpath 等路径入口处直接重定向，使 daemon 日志落到测试可读的 workDir/log。
// 与 conf 目录重定向同款模式；realpath 命中后 UbseLoggerFilesink 后续 I/O
// 均使用重定向后的真实路径，无需再拦截。
std::string RedirectUbseLogPath(const char* path)
{
    if (path == nullptr) {
        return "";
    }
    const char* itLogDir = getenv("UBSE_IT_LOG_PATH");
    if (itLogDir == nullptr || itLogDir[0] == '\0') {
        return path;
    }
    std::string original(path);
    std::string logDir(itLogDir);
    if (original == UBSE_DEFAULT_LOG_DIR) {
        return logDir;
    }
    if (original.rfind(std::string(UBSE_DEFAULT_LOG_DIR) + "/", 0) == 0) {
        return logDir + original.substr(strlen(UBSE_DEFAULT_LOG_DIR));
    }
    return original;
}

// Sysfs paths read by UbseNodeControllerCollector via std::ifstream.
// When UBSE_IT_SYSFS_DIR is set, redirect these paths so the collector
// reads from the IT-generated virtual sysfs tree instead of the real
// kernel filesystem (which doesn't exist in CI / x86 containers).
constexpr const char* SYSFS_NODE_PREFIX = "/sys/devices/system/node/";
constexpr const char* SYSFS_CPU_PREFIX = "/sys/devices/system/cpu/";
constexpr const char* SYSFS_OBMM_PREFIX = "/sys/kernel/obmm_mempool/";
constexpr const char* SYSFS_DEVICES_OBMM = "/sys/devices/obmm";
constexpr const char* SYSFS_UB_PREFIX = "/sys/bus/ub/";
constexpr const char* PROC_FIB_TRIE = "/proc/net/fib_trie";
constexpr const char* UBSE_IT_SYSFS_DIR_ENV = "UBSE_IT_SYSFS_DIR";
constexpr const char* PROC_PREFIX = "/proc/";
constexpr const char* NUMA_MAPS_SUFFIX = "/numa_maps";

// 仅匹配 /proc/<纯数字pid>/numa_maps，不干扰 /proc/net/fib_trie 等其他 proc 路径
bool IsProcPidNumaMapsPath(const std::string& path)
{
    const size_t pidStart = strlen(PROC_PREFIX);
    if (path.rfind(PROC_PREFIX, 0) != 0 || path.size() <= pidStart) {
        return false;
    }
    const size_t mapsSlash = path.find('/', pidStart);
    if (mapsSlash == std::string::npos || mapsSlash == pidStart ||
        path.compare(mapsSlash, std::string::npos, NUMA_MAPS_SUFFIX) != 0) {
        return false;
    }
    return std::all_of(path.begin() + pidStart, path.begin() + mapsSlash,
                       [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::string RedirectSysfsPath(const char* path)
{
    if (path == nullptr) {
        return "";
    }
    const char* sysfsDir = getenv(UBSE_IT_SYSFS_DIR_ENV);
    if (sysfsDir == nullptr || sysfsDir[0] == '\0') {
        return path;
    }
    std::string original(path);
    if (original.rfind(SYSFS_NODE_PREFIX, 0) == 0) {
        return std::string(sysfsDir) + original;
    }
    if (original.rfind(SYSFS_CPU_PREFIX, 0) == 0) {
        return std::string(sysfsDir) + original;
    }
    if (original.rfind(SYSFS_OBMM_PREFIX, 0) == 0) {
        return std::string(sysfsDir) + original;
    }
    // obmm 设备元数据树：obmm_stub 落盘的 obmm_shmdev<N>/ 供 daemon 重启恢复账本
    if (original.rfind(SYSFS_DEVICES_OBMM, 0) == 0 &&
        (original.size() == strlen(SYSFS_DEVICES_OBMM) || original[strlen(SYSFS_DEVICES_OBMM)] == '/')) {
        return std::string(sysfsDir) + original;
    }
    if (original.rfind(SYSFS_UB_PREFIX, 0) == 0) {
        return std::string(sysfsDir) + original;
    }
    if (original == PROC_FIB_TRIE) {
        return std::string(sysfsDir) + original;
    }
    if (IsProcPidNumaMapsPath(original)) {
        return std::string(sysfsDir) + original;
    }
    return original;
}
} // namespace

// ============================================================
// gethostname stub: 每节点通过 UBSE_IT_HOSTNAME 环境变量上报唯一主机名
// (it-node-<slotId>)，未设置时回落真实主机名。用于满足
// group/provider 配置要求的主机名唯一性。
// ============================================================

typedef int (*gethostname_func_t)(char*, size_t);
static gethostname_func_t real_gethostname_func = nullptr;

static void init_real_gethostname()
{
    if (real_gethostname_func == nullptr) {
        real_gethostname_func = reinterpret_cast<gethostname_func_t>(dlsym(RTLD_NEXT, "gethostname"));
    }
}

extern "C" int gethostname(char* name, size_t len)
{
    init_real_gethostname();
    const char* itHostname = getenv("UBSE_IT_HOSTNAME");
    if (itHostname != nullptr && itHostname[0] != '\0') {
        size_t required = strlen(itHostname) + 1;
        if (len < required) {
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(name, itHostname, required);
        return 0;
    }
    if (real_gethostname_func == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return real_gethostname_func(name, len);
}
typedef int (*open_func_t)(const char*, int, mode_t);
static open_func_t real_open_func = nullptr;

static void init_real_open()
{
    if (real_open_func == nullptr) {
        real_open_func = reinterpret_cast<open_func_t>(dlsym(RTLD_NEXT, "open"));
    }
}

extern "C" int open(const char* pathname, int flags, ...)
{
    init_real_open();
    if (real_open_func == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, mode_t);
        va_end(args);
    }

    if (!g_runtimeReady) {
        return real_open_func(pathname, flags, mode);
    }

    // obmm 设备 priv 等元数据用裸 open 读取，须同样走虚拟 sysfs 树
    std::string redirected = RedirectSysfsPath(pathname);
    // 证书导入(ubsectl import cert)经 open(O_CREAT) 落盘，重定向到节点 cert 目录
    redirected = RedirectUbseCertPath(redirected.c_str());
    // 插件目录下的文件经 open 读取时同样重定向，UbsePluginLoader 遍历插件目录才找得到重定向路径
    redirected = RedirectUbsePluginPath(redirected.c_str());

    // 模拟设备访问，UBSE 仍执行真实 open/mmap/copy/munmap/close 流程。
    if (IsObmmDevicePath(redirected.c_str())) {
        return real_open_func("/dev/zero", flags, mode);
    }
    const char* seiPath = getenv("UBSE_IT_SEI_FILE_PATH");
    if (seiPath != nullptr && seiPath[0] != '\0' && pathname != nullptr &&
        strcmp(pathname, "/proc/sys/kernel/arm64_sync_sei") == 0) {
        redirected = seiPath;
        if ((flags & O_CREAT) == 0) {
            flags |= O_CREAT;
            mode = 0644;
        }
    }

    return real_open_func(redirected.c_str(), flags, mode);
}

// 仅对模拟 OBMM 设备的 switch 偏移返回可读写零页，不模拟内核切换或数据保真。
extern "C" void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset)
{
    if (g_runtimeReady && (offset == (1LL << 61) || offset == (1LL << 60))) {
        struct stat info {
        };
        if (fstat(fd, &info) == 0 && S_ISCHR(info.st_mode) && info.st_rdev == makedev(1, 5)) {
            offset = 0;
        }
    }
    return reinterpret_cast<void*>(syscall(SYS_mmap, addr, length, prot, flags, fd, offset));
}

// ============================================================
// popen stub: intercept sysctl arm64_sync_sei writes via popen,
// redirecting to UBSE_IT_SEI_FILE_PATH.  The production code
// writes SEI via "popen("sudo /usr/sbin/sysctl -w kernel.arm64_sync_sei=X 2>&1")",
// which bypasses the open() stub (sudo/sysctl ignore LD_PRELOAD).
// ============================================================

typedef FILE* (*popen_func_t)(const char*, const char*);
static popen_func_t real_popen_func = nullptr;

static void init_real_popen()
{
    if (real_popen_func == nullptr) {
        real_popen_func = reinterpret_cast<popen_func_t>(dlsym(RTLD_NEXT, "popen"));
    }
}

extern "C" FILE* popen(const char* command, const char* mode)
{
    init_real_popen();
    if (real_popen_func == nullptr) {
        errno = ENOSYS;
        return nullptr;
    }

    if (!g_runtimeReady) {
        return real_popen_func(command, mode);
    }

    const char* seiPath = getenv("UBSE_IT_SEI_FILE_PATH");
    if (seiPath != nullptr && seiPath[0] != '\0' && command != nullptr) {
        const char* key = "arm64_sync_sei=";
        const char* pos = strstr(command, key);
        if (pos != nullptr) {
            pos += strlen(key);
            if (*pos == '0' || *pos == '1') {
                FILE* f = fopen(seiPath, "w");
                if (f != nullptr) {
                    fputc(*pos, f);
                    fclose(f);
                }
            }
            return real_popen_func("echo ok", "r");
        }
    }

    // sysSentry IT 模拟：生产机上由 sentryctl 查询/配置 sysSentry 服务，
    // IT 环境无该命令。这里拦截以保证节点健康状态可判定为 ok：
    //   - "sentryctl status ..." => 输出 RUNNING，使 isSentryMsgMonitorRunning=true
    //   - "sentryctl set ..."    => 返回成功（exit 0），使 sysSentry 配置成功
    if (command != nullptr && strstr(command, "sentryctl") != nullptr) {
        if (strstr(command, "status") != nullptr) {
            return real_popen_func("echo status: RUNNING", "r");
        }
        return real_popen_func("echo ok", "r");
    }

    return real_popen_func(command, mode);
}

// ============================================================
// /etc/ubse path redirection: redirect config directory access
// to the IT node workDir so Init("/etc/ubse") sees an empty
// directory (or the IT-generated ubse.conf if -f is also set).
// This is needed because CI environments lack /etc/ubse/ and
// the test user has no permission to create it. By redirecting
// opendir and lstat for /etc/ubse paths, UbseConfigManager::Init
// succeeds even when /etc/ubse/ doesn't physically exist.
// ============================================================

static DIR* (*real_opendir)(const char*) = nullptr;
static int (*real_lstat)(const char*, struct stat*) = nullptr;
static FILE* (*real_fopen64)(const char*, const char*) = nullptr;
static int (*real_stat)(const char*, struct stat*) = nullptr;
static int (*real_open)(const char*, int, ...) = nullptr;
static int (*real_openat)(int, const char*, int, ...) = nullptr;

static void init_real_conf_funcs()
{
    if (real_opendir == nullptr) {
        real_opendir = reinterpret_cast<DIR* (*)(const char*)>(dlsym(RTLD_NEXT, "opendir"));
    }
    if (real_lstat == nullptr) {
        real_lstat = reinterpret_cast<int (*)(const char*, struct stat*)>(dlsym(RTLD_NEXT, "lstat"));
    }
    if (real_fopen64 == nullptr) {
        real_fopen64 = reinterpret_cast<FILE* (*)(const char*, const char*)>(dlsym(RTLD_NEXT, "fopen64"));
    }
    if (real_stat == nullptr) {
        real_stat = reinterpret_cast<int (*)(const char*, struct stat*)>(dlsym(RTLD_NEXT, "stat"));
    }
    if (real_open == nullptr) {
        real_open = reinterpret_cast<int (*)(const char*, int, ...)>(dlsym(RTLD_NEXT, "open"));
    }
    if (real_openat == nullptr) {
        real_openat = reinterpret_cast<int (*)(int, const char*, int, ...)>(dlsym(RTLD_NEXT, "openat"));
    }
}

extern "C" DIR* opendir(const char* name)
{
    init_real_conf_funcs();
    if (real_opendir == nullptr) {
        errno = ENOSYS;
        return nullptr;
    }
    std::string redirected = RedirectSysfsPath(name);
    redirected = RedirectUbseConfPath(redirected.c_str());
    redirected = RedirectUbseLogPath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    return real_opendir(redirected.c_str());
}

extern "C" int lstat(const char* path, struct stat* buf)
{
    // OBMM device files don't exist in IT; return a fake stat result
    if (IsObmmDevicePath(path)) {
        if (buf != nullptr) {
            memset(buf, 0, sizeof(struct stat));
            buf->st_mode = S_IFCHR | 0660;
            buf->st_uid = getuid();
            buf->st_gid = getgid();
        }
        return 0;
    }

    init_real_conf_funcs();
    if (real_lstat == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    std::string redirected = RedirectSysfsPath(path);
    redirected = RedirectUbseConfPath(redirected.c_str());
    redirected = RedirectUbseCertPath(redirected.c_str());
    redirected = RedirectUbseLogPath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    redirected = RedirectUbseRuntimePath(redirected.c_str());
    return real_lstat(redirected.c_str(), buf);
}

extern "C" FILE* fopen64(const char* path, const char* mode)
{
    init_real_conf_funcs();
    if (real_fopen64 == nullptr) {
        errno = ENOSYS;
        return nullptr;
    }
    std::string redirected = RedirectSysfsPath(path);
    redirected = RedirectUbseConfPath(redirected.c_str());
    redirected = RedirectUbseCertPath(redirected.c_str());
    redirected = RedirectUbseLogPath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    return real_fopen64(redirected.c_str(), mode);
}

// fopen and fopen64 are aliased on 64-bit glibc; intercept both to be safe.
extern "C" FILE* fopen(const char* path, const char* mode) __attribute__((alias("fopen64")));

// open64 aliased on 64-bit glibc; the merged open() above handles both
// sysfs/obmm/SEI and cert-path redirection.
extern "C" int open64(const char* pathname, int flags, ...) __attribute__((alias("open")));

extern "C" int openat(int dirfd, const char* pathname, int flags, ...)
{
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list ap;
        va_start(ap, flags);
        mode = static_cast<mode_t>(va_arg(ap, int));
        va_end(ap);
    }
    init_real_conf_funcs();
    if (real_openat == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    std::string redirected = RedirectSysfsPath(pathname);
    redirected = RedirectUbseCertPath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    return real_openat(dirfd, redirected.c_str(), flags, mode);
}

extern "C" int openat64(int dirfd, const char* pathname, int flags, ...) __attribute__((alias("openat")));

extern "C" int stat(const char* path, struct stat* buf)
{
    // OBMM device files don't exist in IT; return a fake stat result
    if (IsObmmDevicePath(path)) {
        if (buf != nullptr) {
            memset(buf, 0, sizeof(struct stat));
            buf->st_mode = S_IFCHR | 0660;
            buf->st_uid = getuid();
            buf->st_gid = getgid();
        }
        return 0;
    }

    init_real_conf_funcs();
    if (real_stat == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    std::string redirected = RedirectSysfsPath(path);
    redirected = RedirectUbseConfPath(redirected.c_str());
    redirected = RedirectUbseCertPath(redirected.c_str());
    redirected = RedirectUbseLogPath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    redirected = RedirectUbseRuntimePath(redirected.c_str());
    return real_stat(redirected.c_str(), buf);
}

// statx is what libstdc++'s std::filesystem::status/exists actually calls on
// modern glibc, so "ubsectl import cert" (CheckCertPath) and any
// std::filesystem-based cert checks bypass the stat() wrapper above.
// Intercept it with the same redirect chain.
static int (*real_statx)(int, const char*, int, unsigned int, struct statx*) = nullptr;

extern "C" int statx(int dirfd, const char* pathname, int flags, unsigned int mask, struct statx* statxbuf)
{
    init_real_conf_funcs();
    if (real_statx == nullptr) {
        real_statx =
            reinterpret_cast<int (*)(int, const char*, int, unsigned int, struct statx*)>(dlsym(RTLD_NEXT, "statx"));
    }
    if (real_statx == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    std::string redirected = RedirectSysfsPath(pathname);
    redirected = RedirectUbseConfPath(redirected.c_str());
    redirected = RedirectUbseCertPath(redirected.c_str());
    redirected = RedirectUbseRuntimePath(redirected.c_str());
    redirected = RedirectUbsePluginPath(redirected.c_str());
    return real_statx(dirfd, redirected.c_str(), flags, mask, statxbuf);
}

// ============================================================
// dlopen redirect for the plugin directory: fs::directory_iterator
// yields entry paths under the original /usr/lib64/ubse_plugin
// prefix (redirection happens at syscall level inside opendir),
// so UbsePluginLoader's dlopen("/usr/lib64/ubse_plugin/x.so")
// must be redirected here as well.
// ============================================================

static void* (*real_dlopen)(const char*, int) = nullptr;

static void init_real_dlopen()
{
    if (real_dlopen == nullptr) {
        real_dlopen = reinterpret_cast<void* (*)(const char*, int)>(dlsym(RTLD_NEXT, "dlopen"));
    }
}

extern "C" void* dlopen(const char* filename, int flags)
{
    init_real_dlopen();
    if (real_dlopen == nullptr) {
        errno = ENOSYS;
        return nullptr;
    }
    if (filename == nullptr) {
        return real_dlopen(filename, flags);
    }
    std::string redirected = RedirectUbsePluginPath(filename);
    return real_dlopen(redirected.c_str(), flags);
}

extern "C" void* dlopen64(const char* filename, int flags) __attribute__((alias("dlopen")));

// ============================================================
// /var/run/ubse runtime path redirection for non-root IT nodes.
// ============================================================

static int (*real_bind)(int, const struct sockaddr*, socklen_t) = nullptr;
static char* (*real_realpath)(const char*, char*) = nullptr;
static int (*real_mkdir)(const char*, mode_t) = nullptr;
static int (*real_chmod)(const char*, mode_t) = nullptr;
static int (*real_chown)(const char*, uid_t, gid_t) = nullptr;
static int (*real_unlink)(const char*) = nullptr;
static int (*real_access)(const char*, int) = nullptr;

static void init_real_runtime_funcs()
{
    if (real_bind == nullptr) {
        real_bind = reinterpret_cast<int (*)(int, const struct sockaddr*, socklen_t)>(dlsym(RTLD_NEXT, "bind"));
    }
    if (real_realpath == nullptr) {
        real_realpath = reinterpret_cast<char* (*)(const char*, char*)>(dlsym(RTLD_NEXT, "realpath"));
    }
    if (real_mkdir == nullptr) {
        real_mkdir = reinterpret_cast<int (*)(const char*, mode_t)>(dlsym(RTLD_NEXT, "mkdir"));
    }
    if (real_chmod == nullptr) {
        real_chmod = reinterpret_cast<int (*)(const char*, mode_t)>(dlsym(RTLD_NEXT, "chmod"));
    }
    if (real_chown == nullptr) {
        real_chown = reinterpret_cast<int (*)(const char*, uid_t, gid_t)>(dlsym(RTLD_NEXT, "chown"));
    }
    if (real_unlink == nullptr) {
        real_unlink = reinterpret_cast<int (*)(const char*)>(dlsym(RTLD_NEXT, "unlink"));
    }
    if (real_access == nullptr) {
        real_access = reinterpret_cast<int (*)(const char*, int)>(dlsym(RTLD_NEXT, "access"));
    }
}

extern "C" int bind(int sockfd, const struct sockaddr* addr, socklen_t addrlen)
{
    init_real_runtime_funcs();
    if (real_bind == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    sockaddr_un redirected{};
    socklen_t redirectedLen = 0;
    if (BuildRedirectedUbseUdsAddr(addr, addrlen, redirected, redirectedLen)) {
        return real_bind(sockfd, reinterpret_cast<const sockaddr*>(&redirected), redirectedLen);
    }
    return real_bind(sockfd, addr, addrlen);
}

extern "C" char* realpath(const char* path, char* resolvedPath)
{
    init_real_runtime_funcs();
    init_real_conf_funcs();
    if (real_realpath == nullptr) {
        errno = ENOSYS;
        return nullptr;
    }

    std::string sysfsRedirected = RedirectSysfsPath(path);
    std::string confRedirected = RedirectUbseConfPath(sysfsRedirected.c_str());
    std::string logRedirected = RedirectUbseLogPath(confRedirected.c_str());
    // hcom 的 OOB TLS 初始化 (net_oob_openssl.cpp VerifyCA) 会对回调返回的 CA
    // 证书路径做 realpath 校验；无挂载环境下 /var/lib/ubse/cert 不存在，必须
    // 与 open/stat/access 一致地重定向到 UBSE_IT_CERT_DIR，否则 hcom 判定
    // “Failed to get valid CA cert path via callback” 导致 TLS 连接失败。
    std::string certRedirected = RedirectUbseCertPath(logRedirected.c_str());
    std::string pluginRedirected = RedirectUbsePluginPath(certRedirected.c_str());
    std::string finalRedirected = RedirectUbseRuntimePath(pluginRedirected.c_str());
    return real_realpath(finalRedirected.c_str(), resolvedPath);
}

extern "C" int mkdir(const char* pathname, mode_t mode)
{
    init_real_runtime_funcs();
    if (real_mkdir == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    std::string redirected = RedirectUbseRuntimePath(pathname);
    return real_mkdir(redirected.c_str(), mode);
}

extern "C" int chmod(const char* pathname, mode_t mode)
{
    // OBMM device files don't exist in IT; chmod is a no-op for them
    if (IsObmmDevicePath(pathname)) {
        return 0;
    }

    init_real_runtime_funcs();
    if (real_chmod == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    std::string redirected = RedirectUbseRuntimePath(pathname);
    return real_chmod(redirected.c_str(), mode);
}

extern "C" int chown(const char* pathname, uid_t owner, gid_t group)
{
    // OBMM device files don't exist in IT; chown is a no-op for them
    if (IsObmmDevicePath(pathname)) {
        return 0;
    }

    init_real_runtime_funcs();
    if (real_chown == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    std::string redirected = RedirectUbseRuntimePath(pathname);
    return real_chown(redirected.c_str(), owner, group);
}

extern "C" int unlink(const char* pathname)
{
    init_real_runtime_funcs();
    if (real_unlink == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    std::string redirected = RedirectUbseRuntimePath(pathname);
    return real_unlink(redirected.c_str());
}

extern "C" int access(const char* pathname, int mode)
{
    // OBMM device files don't exist in IT; pretend they are accessible
    if (IsObmmDevicePath(pathname)) {
        return 0;
    }

    init_real_runtime_funcs();
    init_real_conf_funcs();
    if (real_access == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    std::string sysfsRedirected = RedirectSysfsPath(pathname);
    std::string confRedirected = RedirectUbseConfPath(sysfsRedirected.c_str());
    std::string logRedirected = RedirectUbseLogPath(confRedirected.c_str());
    std::string certRedirected = RedirectUbseCertPath(logRedirected.c_str());
    std::string pluginRedirected = RedirectUbsePluginPath(certRedirected.c_str());
    std::string finalRedirected = RedirectUbseRuntimePath(pluginRedirected.c_str());
    return real_access(finalRedirected.c_str(), mode);
}

// ============================================================
// connect stub: bind IT election TCP sockets to the node IP
// ============================================================

static int (*real_connect)(int, const struct sockaddr*, socklen_t) = nullptr;

static void init_real_connect()
{
    if (real_connect == nullptr) {
        real_connect = reinterpret_cast<int (*)(int, const struct sockaddr*, socklen_t)>(dlsym(RTLD_NEXT, "connect"));
    }
}

extern "C" int connect(int sockfd, const struct sockaddr* addr, socklen_t addrlen)
{
    init_real_connect();
    if (real_connect == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    BindElectionTcpSourceIfNeeded(sockfd, addr, addrlen);
    sockaddr_un redirected{};
    socklen_t redirectedLen = 0;
    if (BuildRedirectedLcneUdsAddr(addr, addrlen, redirected, redirectedLen)) {
        return real_connect(sockfd, reinterpret_cast<const sockaddr*>(&redirected), redirectedLen);
    }
    if (BuildRedirectedUbseUdsAddr(addr, addrlen, redirected, redirectedLen)) {
        return real_connect(sockfd, reinterpret_cast<const sockaddr*>(&redirected), redirectedLen);
    }
    return real_connect(sockfd, addr, addrlen);
}

// ============================================================
// getgrnam stub: fake ubm_nuds group
// ============================================================

static struct group fake_ubm_group;
static char fake_ubm_group_name[] = "ubm_nuds";
static char* fake_ubm_group_members[1] = {nullptr};

static struct group* (*real_getgrnam)(const char*) = nullptr;

static void init_real_getgrnam()
{
    if (real_getgrnam == nullptr) {
        real_getgrnam = reinterpret_cast<struct group* (*)(const char*)>(dlsym(RTLD_NEXT, "getgrnam"));
    }
}

extern "C" struct group* getgrnam(const char* name)
{
    if (name != nullptr && strcmp(name, "ubm_nuds") == 0) {
        fake_ubm_group.gr_name = fake_ubm_group_name;
        fake_ubm_group.gr_passwd = nullptr;
        fake_ubm_group.gr_gid = getgid();
        fake_ubm_group.gr_mem = fake_ubm_group_members;
        return &fake_ubm_group;
    }
    init_real_getgrnam();
    if (real_getgrnam == nullptr) {
        return nullptr;
    }
    return real_getgrnam(name);
}

// ============================================================
// passwd stubs: make API permission checks see the built-in ubse user.
// ============================================================

static struct passwd fake_ubse_passwd;
static char fake_ubse_user_name[] = "ubse";
static char fake_ubse_user_passwd[] = "x";
static char fake_ubse_user_gecos[] = "ubse IT user";
static char fake_ubse_user_dir[] = "/tmp";
static char fake_ubse_user_shell[] = "/sbin/nologin";

static void FillFakeUbsePasswd(struct passwd& pwd, uid_t uid)
{
    pwd.pw_name = fake_ubse_user_name;
    pwd.pw_passwd = fake_ubse_user_passwd;
    pwd.pw_uid = uid;
    pwd.pw_gid = getgid();
    pwd.pw_gecos = fake_ubse_user_gecos;
    pwd.pw_dir = fake_ubse_user_dir;
    pwd.pw_shell = fake_ubse_user_shell;
}

extern "C" struct passwd* getpwuid(uid_t uid)
{
    FillFakeUbsePasswd(fake_ubse_passwd, uid);
    return &fake_ubse_passwd;
}

extern "C" int getpwuid_r(uid_t uid, struct passwd* pwd, char* buf, size_t buflen, struct passwd** result)
{
    if (pwd == nullptr || result == nullptr) {
        return EINVAL;
    }

    const size_t nameLen = strlen(UBSE_IT_AUTH_USER) + 1;
    if (buf == nullptr || buflen < nameLen) {
        *result = nullptr;
        return ERANGE;
    }

    memcpy(buf, UBSE_IT_AUTH_USER, nameLen);
    FillFakeUbsePasswd(*pwd, uid);
    pwd->pw_name = buf;
    *result = pwd;
    return 0;
}

// ============================================================
// getifaddrs/freeifaddrs stub: return UBSE_IT_NODE_IP as the only
// interface address. UbseNetUtil::GetIpInfo and FindSameNetMask call
// getifaddrs to enumerate local IPs; in IT each node should only see
// its own assigned IP (UBSE_IT_NODE_IP), not the host's real interfaces.
// ============================================================

struct ifaddrs g_itIfaddr;
struct sockaddr_in g_itIfaddrAddr;
char g_itIfaddrName[] = "lo";

extern "C" int getifaddrs(struct ifaddrs** ifap)
{
    if (ifap == nullptr) {
        errno = EFAULT;
        return -1;
    }
    const char* nodeIp = getenv("UBSE_IT_NODE_IP");
    if (nodeIp == nullptr || nodeIp[0] == '\0') {
        // No IT node IP configured; fall back to real getifaddrs
        static int (*real_getifaddrs)(struct ifaddrs**) = nullptr;
        if (real_getifaddrs == nullptr) {
            real_getifaddrs = reinterpret_cast<int (*)(struct ifaddrs**)>(dlsym(RTLD_NEXT, "getifaddrs"));
        }
        if (real_getifaddrs == nullptr) {
            errno = ENOSYS;
            return -1;
        }
        return real_getifaddrs(ifap);
    }
    // Build a single-entry ifaddrs with the IT node IP
    memset(&g_itIfaddrAddr, 0, sizeof(g_itIfaddrAddr));
    g_itIfaddrAddr.sin_family = AF_INET;
    if (inet_pton(AF_INET, nodeIp, &g_itIfaddrAddr.sin_addr) != 1) {
        errno = EINVAL;
        return -1;
    }
    memset(&g_itIfaddr, 0, sizeof(g_itIfaddr));
    g_itIfaddr.ifa_next = nullptr;
    g_itIfaddr.ifa_name = g_itIfaddrName;
    g_itIfaddr.ifa_addr = reinterpret_cast<struct sockaddr*>(&g_itIfaddrAddr);
    g_itIfaddr.ifa_netmask = nullptr;
    g_itIfaddr.ifa_ifu.ifu_broadaddr = nullptr;
    g_itIfaddr.ifa_data = nullptr;
    g_itIfaddr.ifa_flags = IFF_UP | IFF_RUNNING | IFF_LOOPBACK;
    *ifap = &g_itIfaddr;
    return 0;
}

extern "C" void freeifaddrs(struct ifaddrs* ifa)
{
    // Our mock returns a static global; nothing to free.
    // Only call real freeifaddrs if the pointer is not ours.
    if (ifa == &g_itIfaddr) {
        return;
    }
    static void (*real_freeifaddrs)(struct ifaddrs*) = nullptr;
    if (real_freeifaddrs == nullptr) {
        real_freeifaddrs = reinterpret_cast<void (*)(struct ifaddrs*)>(dlsym(RTLD_NEXT, "freeifaddrs"));
    }
    if (real_freeifaddrs != nullptr) {
        real_freeifaddrs(ifa);
    }
}

// ============================================================
// sleep stub: redirect sleep() to 10ms regardless of argument
// ============================================================

extern "C" unsigned int sleep(unsigned int seconds)
{
    (void)seconds;
    usleep(10000); // 10ms
    return 0;
}
