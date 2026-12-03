/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026-2026. All rights reserved.
 * ubs-engine is licensed under Mulan PSL v2.
 */

#include <sched.h>
#include <sys/mount.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

void BindMount(const std::string& source, const std::string& target)
{
    std::filesystem::create_directories(target);
    if (mount(source.c_str(), target.c_str(), nullptr, MS_BIND, nullptr) != 0) {
        std::cerr << "[WARN] bind mount " << target << " failed, errno=" << errno << std::endl;
    }
}

void SetupMountNamespace(const std::string& workDir)
{
    if (unshare(CLONE_NEWNS) != 0) {
        std::cerr << "[WARN] unshare(CLONE_NEWNS) failed, errno=" << errno
                  << " (restricted container without CAP_SYS_ADMIN; skip bind mounts, daemon relies on"
                  << " LD_PRELOAD path redirection for /var/run/ubse, /etc/ubse, /var/log/ubse and"
                  << " /usr/lib64/ubse_plugin)" << std::endl;
        return;
    }
    if (mount("none", "/", nullptr, MS_PRIVATE | MS_REC, nullptr) != 0) {
        std::cerr << "[WARN] making mount namespace private failed, errno=" << errno << std::endl;
    }
    BindMount(workDir + "/run", "/var/run/ubse");
    BindMount(workDir + "/log", "/var/log/ubse");
    // 源目录已缩短（UDS 路径长度约束），挂载目标保持生产路径约定不变：
    // daemon 侧仍按 /run/ubm/socket/ubm_nuds/restconf.sock 访问，映射到 workdir/run/ubm/restconf.sock
    BindMount(workDir + "/run/ubm", "/run/ubm/socket/ubm_nuds");
    BindMount(workDir + "/plugin", "/usr/lib64/ubse_plugin");
    // Per-node certificate isolation: the daemon reads hardcoded cert paths
    // (/var/lib/ubse/cert for com-engine TLS, /var/lib/ubse/lcne_cert for
    // http/vsock). Bind-mounting per-node cert dirs hides the host's certs
    // so every IT node uses its own certificate set.
    BindMount(workDir + "/cert", "/var/lib/ubse/cert");
    BindMount(workDir + "/lcne_cert", "/var/lib/ubse/lcne_cert");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 5) {
        std::cerr << "usage: ubse_it_node_launcher <binary> <work-dir> <privileged> <stub-lib-dir>" << std::endl;
        return 2;
    }

    const std::string binaryPath = argv[1];
    const std::string workDir = argv[2];
    if (std::string(argv[3]) == "1") {
        SetupMountNamespace(workDir);
    }
    const std::string stubLibDir = argv[4];
    if (!stubLibDir.empty()) {
        setenv("LD_LIBRARY_PATH", stubLibDir.c_str(), 1);
        const std::string preloadPath = stubLibDir + "/libubse_interface_preload.so";
        setenv("LD_PRELOAD", preloadPath.c_str(), 1);
    }
    if (chdir(workDir.c_str()) != 0) {
        std::cerr << "failed to chdir to " << workDir << ", errno=" << errno << std::endl;
        return 3;
    }
    execl(binaryPath.c_str(), binaryPath.c_str(), static_cast<char*>(nullptr));
    std::cerr << "failed to exec " << binaryPath << ", errno=" << errno << std::endl;
    return 4;
}
