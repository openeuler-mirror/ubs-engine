# UBS Engine API 参考指南

## 前言

**概述**

UBS Engine（UBSE）提供了UBSE程序及其相应的SDK开发库。开发者可以利用该SDK访问UBSE提供的服务，从而实现对内存等资源的调度与管理。

UBSE SDK通过三种形式提供：

- so动态链接库：C和C++语言的开发。
- Python开发库：支持python协议栈开发。
- Go SDK源码库：支持Go协议栈通过import导入开发。

**介绍**

本文主要介绍UBS Engine SDK对外提供的API。UBS Engine SDK使用C语言开发，对外提供C语言API接口。

**约束条件**

UBS Engine对外接口的访问入口，是sock文件/run/ubse/ubse.sock，sock文件的安全访问，基于文件权限控制，其属主为ubse，mode为660，如下：

```shell
srw-rw---- ubse ubse /run/ubse/ubse.sock
```

加入ubse group的用户，才能访问UBSE的SDK接口。

## libubse client

### ubs\_engine\_client\_initialize

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine.h>
int32_t ubs_engine_client_initialize(const char *ubs_engine_uds_path);
```

**描述 DESCRIPTION**

创建ubse客户端，完成内部资源申请，记录uds\_path信息

在后续的流程中，根据传入的uds\_path创建与ubse服务端的socket连接，并将业务端请求发送给ubse服务端，并等待服务端返回结果。

**参数 Parameters**

| name                   | IN/OUT | description                                                                                                                                                  |
| ---------------------- | ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| ubs\_engine\_uds\_path | IN     | ubse服务端的uds文件路径<br>传入空路径，则采用ubse默认地址/var/run/ubse/ubse.sock<br>路径长度限制：遵从linux `sun_path` 的大小是 108 字节 (`#define UNIX_PATH_MAX 108`)，所以路径不能超过 107 个字符（不含结尾的空字符 `\0`） |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description  |
| -------------------------------- | ------------ |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE | 参数数据长度超108字节 |
| UBS\_ENGINE\_ERR\_RESOURCE       | 资源创建失败       |

**约束 CONSTRAINTS**

暂无

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，并基于客户端完成后续操作。

```c
#include <stdio.h>
#include <ubs_engine.h>

int main(void)
{
    int32_t ret;

    char *path = "/var/run/ubse/ubse.sock";
    ret = ubs_engine_client_initialize(path);
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }
        
    /* Do your work here... */

    /* Do your work here... */

    return 0;
}
```

### ubs\_engine\_client\_finalize

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine.h>
void ubs_engine_client_finalize(void);
```

**描述 DESCRIPTION**

销毁ubse客户端，完成内部资源释放

**参数 PARAMETERS**

无

**返回值 RETURN VALUE**

无

**错误 ERRORS**

无

**约束 CONSTRAINTS**

暂无

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，并基于客户端完成后续操作，并销毁客户端，释放资源。

```c
#include <stdio.h>
#include <ubs_engine.h>

int main(void)
{
    int32_t ret;

    char *path = "/var/run/ubse/ubse.sock";
    ret = ubs_engine_client_initialize(path);
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }
        
    /* Do your work here... */

    ubs_engine_client_finalize();

    return 0;
}
```

## libubse log

### ubs_engine_log_callback_register

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_log.h>
void ubs_engine_log_callback_register(ubs_engine_log_handler handler);
```

**描述 DESCRIPTION**

注册日志回调函数。

如果没有注册日志函数，或者传入空指针，则采用标准输出打印日志；如果注册了回调函数，则后续日志通过回调函数返回给调用方处理。

**参数 PARAMETERS**

| name | IN/OUT | description |
| --- | --- | --- |
| handler | IN | 日志回调函数 |

- 数据结构说明

```c
typedef void (*ubs_engine_log_handler)(uint32_t level, const char *message);
```

字段说明：

| name | description |
| --- | --- |
| level | 日志级别，类型为 `uint32_t` |
| message | 日志消息内容，字符串以 `\0` 结尾 |

日志级别取值如下：

| level | enum | description |
| --- | --- | --- |
| `0` | `DEBUG` | 调试日志 |
| `1` | `INFO` | 普通信息日志 |
| `2` | `WARN` | 告警日志 |
| `3` | `ERROR` | 错误日志 |

**返回值 RETURN VALUE**

无。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

传入 `NULL` 时，日志输出回退到标准输出。

回调函数由调用方提供，调用方需要自行保证回调函数内部的线程安全和资源管理安全。

**附注 NOTES**

该接口只负责注册日志处理函数，不负责日志级别过滤。

**样例 EXAMPLES**

以下程序注册一个简单的日志回调函数，将日志打印到标准输出。

```c
#include <stdio.h>
#include <ubs_engine_log.h>

static void simple_log_handler(uint32_t level, const char *message)
{
    printf("[level=%u] %s\n", level, message ? message : "(null)");
}

int main(void)
{
    ubs_engine_log_callback_register(simple_log_handler);

    /* Do your work here... */

    return 0;
}
```

如果希望恢复为标准输出方式，也可以传入空指针：

```c
#include <ubs_engine_log.h>

int main(void)
{
    ubs_engine_log_callback_register(NULL);
    return 0;
}
```

## libubse topo

### ubs\_topo\_node\_list

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_topo.h>
int32_t ubs_topo_node_list(ubs_topo_node_t **node_list, uint32_t *node_cnt);
```

**描述 DESCRIPTION**

查询全量节点信息。

**参数 PARAMETERS**

| name       | IN/OUT | description                  |
| ---------- | ------ |------------------------------|
| node\_list | OUT    | 节点信息数组，调用方需要使用 `free` 主动释放内存 |
| node\_cnt  | OUT    | 节点信息个数，范围 `[0, 512]`         |

- 数据结构说明

```c
#define UBS_TOPO_SOCKET_NUM 2
#define UBS_TOPO_IPADDR_NUM 50
#define UBS_TOPO_NUMA_NUM 4

typedef struct {
    int32_t af;           // 地址族，ipv4为AF_INET，ipv6为AF_INET6
    struct in_addr ipv4;  // ipv4地址
    struct in6_addr ipv6; // IPv6地址
} ubs_topo_ip_address_t;

typedef struct {
    uint32_t slot_id;                                      // 节点唯一标识
    uint32_t socket_id[UBS_TOPO_SOCKET_NUM];               // socket id 列表
    uint32_t numa_ids[UBS_TOPO_SOCKET_NUM][UBS_TOPO_NUMA_NUM]; // socket 下的 numa id 列表
    ubs_topo_ip_address_t ips[UBS_TOPO_IPADDR_NUM];        // IP 地址列表
    char host_name[HOST_NAME_MAX];                         // 主机名
} ubs_topo_node_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

当前只支持 CPU 节点。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化 UBSE 客户端，并查询全量节点信息。

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_topo.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_topo_node_t *node_list = NULL;
    uint32_t node_cnt = 0;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_topo_node_list(&node_list, &node_cnt);
    if (ret != UBS_SUCCESS) {
        perror("get nodes failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    free(node_list);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_topo\_node\_local\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_topo.h>
int32_t ubs_topo_node_local_get(ubs_topo_node_t *node);
```

**描述 DESCRIPTION**

查询本节点信息。

**参数 PARAMETERS**

| name | IN/OUT | description |
| ---- | ------ | ----------- |
| node | OUT    | 节点信息        |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

当前只支持 CPU 节点。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化 UBSE 客户端，并查询本节点信息。

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_topo.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_topo_node_t local_node;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_topo_node_local_get(&local_node);
    if (ret != UBS_SUCCESS) {
        perror("get local node failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_topo\_link\_list

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_topo.h>
int32_t ubs_topo_link_list(ubs_topo_link_t **cpu_links, uint32_t *cpu_link_cnt);
```

**描述 DESCRIPTION**

查询所有 CPU 类型节点的组网拓扑信息，粒度为硬件连线。

**参数 PARAMETERS**

| name           | IN/OUT | description                      |
| -------------- | ------ |----------------------------------|
| cpu\_links     | OUT    | CPU 连接信息数组，调用方需要使用 `free` 主动释放内存 |
| cpu\_link\_cnt | OUT    | CPU 连接信息个数，范围 `[0, 1024]`        |

- 数据结构说明

```c
typedef struct {
    uint32_t slot_id;        // 节点id
    uint32_t socket_id;      // socket id, 0xFFFFFFFF表示无效值
    uint32_t port_id;        // 端口id
    uint32_t peer_slot_id;   // 对端节点id
    uint32_t peer_socket_id; // 对端socket id, 0xFFFFFFFF表示无效值
    uint32_t peer_port_id;   // 对端端口id
} ubs_topo_link_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

暂无。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化 UBSE 客户端，并查询 CPU 拓扑连线信息。

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_topo.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_topo_link_t *cpu_links = NULL;
    uint32_t cpu_link_cnt = 0;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_topo_link_list(&cpu_links, &cpu_link_cnt);
    if (ret != UBS_SUCCESS) {
        perror("get node cpu list failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    free(cpu_links);
    ubs_engine_client_finalize();
    return 0;
}
```

## libubse mem

### ubs\_mem\_numastat\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numastat_get(uint32_t slot_id, ubs_mem_numastat_t **numa_mems, uint32_t *numa_mem_cnt);
```

**描述 DESCRIPTION**

查询指定节点numa信息，仅返回可用节点的numa信息，当前只支持本地numa内存，后续会增加远端numa。

**参数 PARAMETERS**

| name           | IN/OUT | description                        |
| -------------- | ------ |------------------------------------|
| slot\_id       | IN     | 节点标识                               |
| numa\_mems     | OUT    | 节点numa信息数组，调用方需要使用 `free` 接口主动释放内存 |
| numa\_mem\_cnt | OUT    | 节点numa信息个数，范围 `[0, 4]`             |

- 数据结构说明

```c
typedef enum {
    NUMA_LOCAL, // 本地numa
    NUMA_REMOTE // 远端numa, 当前不支持
} ubs_mem_numa_type_t;

typedef struct {
    uint32_t slot_id;              // 节点唯一标识, 采用slotid, 与UBM保持一致
    uint32_t socket_id;            // socket id
    uint32_t numa_id;              // 节点中的numa id
    ubs_mem_numa_type_t numa_type; // numa类型
    uint32_t mem_lend_ratio;       // 池化内存借出比例上限
    uint64_t mem_total;            // 内存总量, 单位字节
    uint64_t mem_free;             // 内存空闲量, 单位字节
    uint32_t huge_pages_2M;        // 2M大页数量
    uint32_t free_huge_pages_2M;   // 2M大页空闲数量
    uint32_t huge_pages_1G;        // 1G大页数量
    uint32_t free_huge_pages_1G;   // 1G大页空闲数量
    uint64_t mem_borrow;           // 借用的内存，单位字节
    uint64_t mem_lend;             // 借出的内存，单位字节
} ubs_mem_numastat_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |
| UBS\_ENGINE\_ERR\_NODE\_NOT\_EXIST   | 查询节点不存在      |
| UBS\_ENGINE\_ERR\_NODE\_FAULT        | 查询节点故障       |

**约束 CONSTRAINTS**

当前只支持本地numa内存

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，并基于客户端完成后续操作。

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    uint32_t node_id = 1;
    uint32_t numa_mem_cnt = 0;
    ubs_mem_numastat_t *numa_mem = NULL;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numastat_get(node_id, &numa_mem, &numa_mem_cnt);
    if (ret != UBS_SUCCESS) {
        perror("get numastat failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    free(numa_mem);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_create

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_create(const char *name, uint64_t size, const ubs_mem_fd_owner_t *owner, mode_t mode,
                          ubs_mem_distance_t distance, ubs_mem_fd_desc_t *fd_desc);
```

**描述 DESCRIPTION**

在本节点创建fd形态的远端内存。

**参数 PARAMETERS**

| name     | IN/OUT | description                                                                 |
| -------- | ------ | --------------------------------------------------------------------------- |
| name     | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| size     | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024`                                      |
| owner    | IN     | 内存资源使用者属主信息，可选参数，`NULL` 不关注该字段                                              |
| mode     | IN     | 内存资源使用者访问权限，可选参数，`0` 不关注该字段                                                 |
| distance | IN     | 内存访问距离                                                                      |
| fd\_desc | OUT    | 内存描述信息                                                                      |

- 数据结构说明

```c
// 使用方进程信息
typedef struct {
    uid_t uid; // 属主进程的运行用户的uid
    gid_t gid; // 属主进程的运行用户的groupid
    pid_t pid; // 属主进程的运行用户的pid, 指定pid时, pid消失后自动释放借用内存(暂不提供)
} ubs_mem_fd_owner_t;

typedef enum {
    MEM_DISTANCE_L0, // L0对应直连节点
    MEM_DISTANCE_L1, // L1对应通过1跳节点, 暂不支持
    MEM_DISTANCE_L2  // L2对应超过1跳节点, 暂不支持
} ubs_mem_distance_t;

typedef struct {
    uint64_t lender_size; // 借出内存大小, 单位Byte, 取值范围大于等于4*1024*1024
    uint32_t slot_id;     // 节点唯一标识, 采用slotid, 与lcne保持一致
    uint32_t socket_id;   // socket id
    uint32_t numa_id;     // 节点中的numa id
    uint32_t port_id;     // 指定链路借用
} ubs_mem_lender_t;

typedef enum {
    UBSE_NOT_EXIST = 0,         // 借用关系不存在
    UBSE_CREATING = 1,          // 正在创建中
    UBSE_DELETING = 2,          // 正在删除中
    UBSE_EXIST = 3,             // 创建成功
    UBSE_ERR_ONLY_IMPORT = 4,   // 只存在借入
    UBSE_ERR_WAIT_UNEXPORT = 5, // 等待unexport执行，对账会执行，可以手动删除
    UBSE_END = 6                // 类型转换边界值, 不表示任何内存状态
} ubs_mem_stage;

#define UBS_MEM_MAX_NAME_LENGTH 48
#define UBS_MEM_MAX_MEMID_NUM 2048

typedef struct {
    char name[UBS_MEM_MAX_NAME_LENGTH];     // 借用标识
    uint32_t memid_cnt;                     // 导出的内存块数量
    uint64_t memids[UBS_MEM_MAX_MEMID_NUM]; // 内存块标识信息，对应设备路径格式为 /dev/obmm_shmdev<memid>
    uint64_t mem_size;                      // 借用大小
    size_t unit_size;                       // 芯片表项拆分粒度, 单位Byte
    ubs_topo_node_t export_node;            // 借出节点, 其中ips字段无效, 需通过topo接口获取
    ubs_topo_node_t import_node;            // 借入节点, 其中ips字段无效, 需通过topo接口获取
    ubs_mem_stage mem_stage;                // 内存状态
} ubs_mem_fd_desc_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description      |
| ------------------------------------ | ---------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针              |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name或者size参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败      |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过     |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在          |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时      |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误      |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由参数owner和mode标识

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_mem_fd_owner_t owner = {
        .uid = getuid(),
        .gid = getgid(),
        .pid = getpid()
    };
    mode_t mode = 0x700;
    const char *name = "test_mem";
    uint64_t size = 1024ULL * 1024ULL * 1024ULL;
    ubs_mem_distance_t dist = MEM_DISTANCE_L0;
    ubs_mem_fd_desc_t fd_desc;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_create(name, size, &owner, mode, dist, &fd_desc);
    if (ret != UBS_SUCCESS) {
        perror("create fd mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_create\_with\_lender

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_create_with_lender(const char *name, const ubs_mem_fd_owner_t *owner, mode_t mode,
                                      const ubs_mem_lender_t *lender, uint32_t lender_cnt, ubs_mem_fd_desc_t *fd_desc);
```

**描述 DESCRIPTION**

指定借出信息，在本节点创建fd形态的远端内存。

**参数 PARAMETERS**

| name        | IN/OUT | description                                                                          |
| ----------- | ------ |--------------------------------------------------------------------------------------|
| name        | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| owner       | IN     | 内存资源使用者属主信息，可选参数，`NULL` 不关注该字段                                                       |
| mode        | IN     | 内存资源使用者访问权限，可选参数，`0` 不关注该字段                                                          |
| lender      | IN     | 借出信息                                                                                 |
| lender\_cnt | IN     | 借出信息个数，最大为4                                                                          |
| fd\_desc    | OUT    | 内存描述信息                                                                               |

- 数据结构说明

```c
typedef struct {
    uint64_t lender_size; // 借出内存大小, 单位Byte, 取值范围大于等于4*1024*1024
    uint32_t slot_id;     // 节点唯一标识, 采用slotid, 与lcne保持一致
    uint32_t socket_id;   // socket id
    uint32_t numa_id;     // 节点中的numa id
    uint32_t port_id;     // 指定链路借用
} ubs_mem_lender_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由参数owner和mode标识

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_mem_fd_owner_t owner = {
        .uid = getuid(),
        .gid = getgid(),
        .pid = getpid()
    };
    mode_t mode = 0x700;
    const char *name = "test_mem";
    ubs_mem_fd_desc_t fd_desc;
    ubs_mem_lender_t lender = {
        .lender_size = 128ULL * 1024ULL * 1024ULL,
        .slot_id = 2,
        .socket_id = UINT32_MAX,
        .numa_id = 1,
        .port_id = UINT32_MAX
    };

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_create_with_lender(name, &owner, mode, &lender, 1, &fd_desc);
    if (ret != UBS_SUCCESS) {
        perror("create fd mem with lender failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_create\_with\_candidate

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_create_with_candidate(const char *name, uint64_t size, const ubs_mem_fd_owner_t *owner, mode_t mode,
                                         const uint32_t *slot_ids, uint32_t slot_cnt, ubs_mem_fd_desc_t *fd_desc);
```

**描述 DESCRIPTION**

指定候选借出节点范围，在本节点创建fd形态的远端内存。

**参数 PARAMETERS**

| name      | IN/OUT | description                                                                          |
| --------- | ------ |--------------------------------------------------------------------------------------|
| name      | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| size      | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024`                                               |
| owner     | IN     | 内存资源使用者属主信息，可选参数，`NULL` 不关注该字段                                                       |
| mode      | IN     | 内存资源使用者访问权限，可选参数，`0` 不关注该字段                                                          |
| slot\_ids | IN     | 候选借出节点范围，最大为16                                                                       |
| slot\_cnt | IN     | 候选借出节点个数                                                                             |
| fd\_desc  | OUT    | 内存描述信息                                                                               |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由参数owner和mode标识

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_mem_fd_owner_t owner = {
        .uid = getuid(),
        .gid = getgid(),
        .pid = getpid()
    };
    mode_t mode = 0x700;
    const char *name = "test_mem";
    uint64_t size = 1024ULL * 1024ULL * 1024ULL;
    uint32_t slot_ids[2] = {1, 2};
    ubs_mem_fd_desc_t fd_desc;

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_create_with_candidate(name, size, &owner, mode, slot_ids, 2, &fd_desc);
    if (ret != UBS_SUCCESS) {
        perror("create fd mem with candidate failed");
        ubs_engine_client_finalize();
        return -1;
    }

    /* Do your work here... */

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_permission

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_permission(const char *name, const ubs_mem_fd_owner_t *owner, mode_t mode);
```

**描述 DESCRIPTION**

改变本节点fd形态远端内存的permission信息。

- 调用该接口能操控的资源：创建资源时的标识与本次调用方的标识相同
- 调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

**参数 PARAMETERS**

| name  | IN/OUT | description                                                                 |
| ----- | ------ | --------------------------------------------------------------------------- |
| name  | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| owner | IN     | 内存资源使用者属主信息，必选参数，不允许为 `NULL`                                                |
| mode  | IN     | 内存资源使用者访问权限，必选参数，不允许为 `0`                                                   |

- 数据结构说明

```c
typedef struct {
    uid_t uid; // 属主进程的运行用户的uid
    gid_t gid; // 属主进程的运行用户的groupid
    pid_t pid; // 属主进程的运行用户的pid
} ubs_mem_fd_owner_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由参数owner和mode标识

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    const char *path = "/var/run/ubse/ubse.sock";
    ubs_mem_fd_owner_t owner = {
        .uid = getuid(),
        .gid = getgid(),
        .pid = getpid()
    };

    ret = ubs_engine_client_initialize(path);
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_permission("test_mem", &owner, 0x700);
    if (ret != UBS_SUCCESS) {
        perror("set permission failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_get(const char *name, ubs_mem_fd_desc_t *fd_desc);
```

**描述 DESCRIPTION**

查询本节点fd形态远端内存信息。

**参数 PARAMETERS**

| name     | IN/OUT | description                                                                 |
| -------- | ------ | --------------------------------------------------------------------------- |
| name     | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| fd\_desc | OUT    | fd内存信息                                                                      |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_fd_desc_t fd_desc;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_get("test_mem", &fd_desc);
    if (ret != UBS_SUCCESS) {
        perror("get fd mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_list

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_list(ubs_mem_fd_desc_t **fd_descs, uint32_t *fd_desc_cnt);
```

**描述 DESCRIPTION**

查询本节点所有fd形态远端内存。

**参数 PARAMETERS**

| name          | IN/OUT | description                          |
| ------------- | ------ |--------------------------------------|
| fd\_descs     | OUT    | fd内存描述信息数组，调用成功后需要使用 `free` 接口主动释放内存 |
| fd\_desc\_cnt | OUT    | fd内存描述信息数组中的元素个数，范围 `[0, 2000]`      |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | 参数超出范围       |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_fd_desc_t *fd_descs = NULL;
    uint32_t fd_desc_cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_list(&fd_descs, &fd_desc_cnt);
    if (ret != UBS_SUCCESS) {
        perror("list fd mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(fd_descs);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_delete

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_delete(const char *name);
```

**描述 DESCRIPTION**

删除本节点指定fd远端内存。

**参数 PARAMETERS**

| name | IN/OUT | description                                                                 |
| ---- | ------ | --------------------------------------------------------------------------- |
| name | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description                                   |
| ------------------------------------ | --------------------------------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针                                           |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围                                    |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败                                   |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过                                  |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在                                       |
| UBS\_ENGINE\_ERR\_IMPORT\_ABSENT     | IMPORT不在位, 无法删除                               |
| UBS\_ENGINE\_ERR\_CREATING           | 正在创建过程中                                       |
| UBS\_ENGINE\_ERR\_DELETING           | 正在删除过程中                                       |
| UBS\_ENGINE\_ERR\_UNIMPORT\_SUCCESS  | UNIMPORT已经成功, unexport失败, 资源没有释放完全, 后续对账能自动回收 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时                                   |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误                                   |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能删除资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

对于异常场景如username、uid改变或者用户被删除，ubse提供cli命令删除内存能力,具体请参考《[ubse_cli_user_guide.md](ubse_cli_user_guide.md)》文档。

**附注 NOTES**

除了 `UBS_SUCCESS` 外，以下返回值可以视为删除成功：

- `UBS_ENGINE_ERR_UNIMPORT_SUCCESS` 表示归还导入成功、归还导出失败，后续对账回收。
- `UBS_ENGINE_ERR_NOT_EXIST` 表示借用关系不存在，无需重复删除。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_delete("test_mem");
    if (ret != UBS_SUCCESS) {
        perror("delete fd mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_create

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_create(const char *name, uint64_t size, ubs_mem_distance_t distance,
                            ubs_mem_numa_desc_t *numa_desc);
```

**描述 DESCRIPTION**

在本节点创建numa形态的远端内存。

**参数 PARAMETERS**

| name       | IN/OUT | description                                                                 |
| ---------- | ------ | --------------------------------------------------------------------------- |
| name       | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name在节点内保持唯一性 |
| size       | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024`                                      |
| distance   | IN     | 内存访问跳数                                                                      |
| numa\_desc | OUT    | 借用形成的远端numa信息                                                               |

- 数据结构说明

```c
#define UBS_MEM_MAX_NAME_LENGTH 48
#define UBSE_MAX_USR_INFO_LENGTH 32

typedef struct {
    char name[UBS_MEM_MAX_NAME_LENGTH];        // 借用标识
    int64_t numaid;                            // 形成远端numa对应的numaid
    ubs_topo_node_t export_node;               // 借出节点, 其中ips字段无效, 需通过topo接口获取
    ubs_topo_node_t import_node;               // 借入节点, 其中ips字段无效, 需通过topo接口获取
    uint64_t size;                             // 借用大小
    ubs_mem_stage mem_stage;                   // 内存状态
    uint8_t usrInfo[UBSE_MAX_USR_INFO_LENGTH]; // 调用方私有数据，UBSE只负责保存，get时原样返回
} ubs_mem_numa_desc_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description      |
| ------------------------------------ | ---------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针              |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name或者size参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败      |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过     |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在          |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时      |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误      |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由操作系统的numa内存管理模块管理

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_numa_desc_t numa_desc;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_create("test_numa", 128ULL * 1024ULL * 1024ULL, MEM_DISTANCE_L0, &numa_desc);
    if (ret != UBS_SUCCESS) {
        perror("create numa mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_create\_with\_lender

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_create_with_lender(const char *name, const ubs_mem_lender_t *lender, uint32_t lender_cnt,
                                        ubs_mem_numa_desc_t *numa_desc);
```

**描述 DESCRIPTION**

指定借出信息，在本节点创建numa形态的远端内存。

**参数 PARAMETERS**

| name        | IN/OUT | description                                                                      |
| ----------- | ------ |----------------------------------------------------------------------------------|
| name        | IN     | 借用标识, name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name节点内保持唯一性 |
| lender      | IN     | 借出信息                                                                             |
| lender\_cnt | IN     | 借出信息个数，最大为4                                                                      |
| numa\_desc  | OUT    | 借用形成的远端numa信息                                                                    |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由操作系统的numa内存管理模块管理

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdint.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_numa_desc_t numa_desc;
    ubs_mem_lender_t lender = {
        .lender_size = 128ULL * 1024ULL * 1024ULL,
        .slot_id = 2,
        .socket_id = UINT32_MAX,
        .numa_id = 1,
        .port_id = UINT32_MAX
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_create_with_lender("test_numa", &lender, 1, &numa_desc);
    if (ret != UBS_SUCCESS) {
        perror("create numa with lender failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_create\_with\_candidate

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_create_with_candidate(const char *name, uint64_t size, const uint32_t *slot_ids, uint32_t slot_cnt,
                                           ubs_mem_numa_desc_t *numa_desc);
```

**描述 DESCRIPTION**

指定候选借出节点，在本节点创建numa形态的远端内存。

**参数 PARAMETERS**

| name       | IN/OUT | description                                                                       |
| ---------- | ------ |-----------------------------------------------------------------------------------|
| name       | IN     | 借用标识, name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name在节点内保持唯一性 |
| size       | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024`                                            |
| slot\_ids  | IN     | 候选借出节点范围                                                                          |
| slot\_cnt  | IN     | 候选借出节点个数，最大为16                                                                    |
| numa\_desc | OUT    | 借用形成的远端numa信息                                                                     |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由操作系统的numa内存管理模块管理

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

候选节点与当前借入节点，必须满足直连要求

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    uint32_t slot_ids[2] = {1, 2};
    ubs_mem_numa_desc_t numa_desc;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_create_with_candidate("test_numa", 128ULL * 1024ULL * 1024ULL, slot_ids, 2, &numa_desc);
    if (ret != UBS_SUCCESS) {
        perror("create numa with candidate failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_get(const char *name, ubs_mem_numa_desc_t *numa_desc);
```

**描述 DESCRIPTION**

查询本节点numa形态远端内存信息。

**参数 PARAMETERS**

| name       | IN/OUT | description   |
| ---------- | ------ | ------------- |
| name       | IN     | 借用标识, name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name节点内保持唯一性 |
| numa\_desc | OUT    | 借用形成的远端numa信息 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_numa_desc_t numa_desc;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_get("test_numa", &numa_desc);
    if (ret != UBS_SUCCESS) {
        perror("get numa failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_list

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_list(ubs_mem_numa_desc_t **numa_descs, uint32_t *numa_desc_cnt);
```

**描述 DESCRIPTION**

查询本节点所有numa形态远端内存。

**参数 PARAMETERS**

| name            | IN/OUT | description                            |
| --------------- | ------ |----------------------------------------|
| numa\_descs     | OUT    | numa内存描述信息数组，调用成功后需要使用 `free` 接口主动释放内存 |
| numa\_desc\_cnt | OUT    | numa内存描述信息数组中的元素个数，范围 `[0, 2000]`            |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | 参数超出范围       |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_numa_desc_t *numa_descs = NULL;
    uint32_t numa_desc_cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_list(&numa_descs, &numa_desc_cnt);
    if (ret != UBS_SUCCESS) {
        perror("list numa mem failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(numa_descs);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_delete

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_delete(const char *name);
```

**描述 DESCRIPTION**

删除本节点指定numa远端内存。

**参数 PARAMETERS**

| name | IN/OUT | description |
| ---- | ------ | ----------- |
| name | IN     | 借用标识, name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name节点内保持唯一性 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description                                   |
| ------------------------------------ | --------------------------------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针                                           |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围                                    |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败                                   |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过                                  |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在                                       |
| UBS\_ENGINE\_ERR\_IMPORT\_ABSENT     | IMPORT不在位, 无法删除                               |
| UBS\_ENGINE\_ERR\_CREATING           | 正在创建过程中                                       |
| UBS\_ENGINE\_ERR\_DELETING           | 正在删除过程中                                       |
| UBS\_ENGINE\_ERR\_UNIMPORT\_SUCCESS  | UNIMPORT已经成功, unexport失败, 资源没有释放完全, 后续对账能自动回收 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时                                   |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误                                   |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能删除资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

对于异常场景如username、uid改变或者用户被删除，ubse提供cli命令删除内存能力,具体请参考《[ubse_cli_user_guide.md](ubse_cli_user_guide.md)》文档。

**附注 NOTES**

除了 `UBS_SUCCESS` 外，以下返回值可以视为删除成功：

- `UBS_ENGINE_ERR_UNIMPORT_SUCCESS` 表示归还导入成功、归还导出失败，后续对账回收。
- `UBS_ENGINE_ERR_NOT_EXIST` 表示借用关系不存在，无需重复删除。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_delete("test_numa");
    if (ret != UBS_SUCCESS) {
        perror("delete numa failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_create

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_create(const char *name, uint64_t size, uint8_t usr_info[32], uint64_t flag,
                           const ubs_mem_nodes_t *region, const ubs_mem_nodes_t *provider);
```

**描述 DESCRIPTION**

创建共享形态的远端内存。

**参数 PARAMETERS**

| name      | IN/OUT | description                                                                                     |
| --------- | ------ | ----------------------------------------------------------------------------------------------- |
| name      | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name全局保持唯一性                       |
| size      | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024`                                                          |
| usr\_info | IN     | 调用方私有数据，UBSE只负责保存，get时原样返回                                                                      |
| flag      | IN     | 额外的内存借用属性，目前支持写接力、自动清理提供方和设置共享内存属性为CacheCoherent（按位组合，每一个二进制位表示一种独立属性）；<br /> **可用标志位定义如下**：<br /> `0x1`: 非写接力 <br />`0x2`: 匿名内存，共享内存没有使用方时，后台对账会自动清理 <br /> `0x4`: 设置共享内存属性为CacheCoherent (默认为NonCacheCoherent)  <br /> **flag使用说明(flag为十进制数)**:  <br /> flag 可以用 `\|` 运算进行赋值,表示开启某个属性，比如：<br /> - 非写接力 + 匿名:`flag= 0x1 \| 0x2 = 3`; <br /> - 匿名+设置共享内存属性为CacheCoherent:`flag = 0x2 \| 0x4 = 6`  <br /> - 非写接力+匿名+设置共享内存属性为CacheCoherent:`flag = 0x1 \| 0x2 \| 0x4 = 7` <br />- 其它属性组合, 使用 `flag \|= 对应标志位` 进行组合即可<br />  **flag其它取值说明**: <br /> 0：默认值，代表三个标志位对应的属性都不选择 |
| region    | IN     | 后续使用共享内存的节点范围，可选参数；`NULL` 表示取集群中全量节点                                                                              |
| provider  | IN     | 资源提供方节点范围，`NULL` 表示不指定                                                                          |

- 数据结构说明

```c
#define UBS_MEM_MAX_SLOT_NUM 16
#define UBS_MEM_MAX_USR_INFO_LEN 32
#define UBS_MEM_FLAG_NO_WR_DELAY 0x1   // 非写接力
#define UBS_MEM_FLAG_SHM_ANONYMOUS 0x2 // 共享内存没有使用方时, 后台对账时自动清理提供方
#define UBS_MEM_FLAG_CACHEABLE 0x4     // 设置cacheableFlag为1

typedef struct {
    uint32_t node_cnt;                        // 实际有效的节点数量
    uint32_t slot_ids[UBS_MEM_MAX_SLOT_NUM];  // 节点ID数组
} ubs_mem_nodes_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description      |
| ------------------------------------ | ---------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针              |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name或者size参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败      |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过     |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在          |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时      |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误      |

**约束 CONSTRAINTS**

资源使用权限分离与管理权限分离

使用者由操作系统的numa内存管理模块管理

资源的管理权限由ubse系统自动授予，权限属于该接口的调用者（使用OS的username/uid标识）

调用者的标识处理原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

借出节点的决策原则：指定provider，则从中选择；没有指定provider，则从region中选择；确保所有节点均能使用共享内存

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    ubs_mem_nodes_t region = {
        .node_cnt = 2,
        .slot_ids = {1, 2}
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_create("demo_shm", 4ULL * 1024ULL * 1024ULL, usr_info, 0, &region, NULL);
    if (ret != UBS_SUCCESS) {
        perror("create shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_create\_with\_affinity

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_create_with_affinity(const char *name, uint64_t size, uint32_t affinity_socket_id,
                                         uint8_t usr_info[32], uint64_t flag, const ubs_mem_nodes_t *region,
                                         const ubs_mem_nodes_t *provider);
```

**描述 DESCRIPTION**

创建指定CPU平面的共享形态远端内存。

**参数 PARAMETERS**

| name                 | IN/OUT | description                            |
| -------------------- | ------ | -------------------------------------- |
| name                 | IN     | 借用标识<br>name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name全局保持唯一性 |
| size                 | IN     | 借用大小，单位Byte，取值范围大于等于 `4 * 1024 * 1024` |
| affinity\_socket\_id | IN     | 亲和的cpu socket\_id                      |
| usr\_info            | IN     | 调用方私有数据，UBSE只负责保存，get时原样返回             |
| flag                 | IN     | 额外的内存借用属性，目前支持写接力、自动清理提供方和设置共享内存属性为CacheCoherent（按位组合，每一个二进制位表示一种独立属性）；<br /> **可用标志位定义如下**：<br /> `0x1`: 非写接力 <br />`0x2`: 匿名内存，共享内存没有使用方时，后台对账会自动清理 <br /> `0x4`: 设置共享内存属性为CacheCoherent (默认为NonCacheCoherent)  <br /> **flag使用说明(flag为十进制数)**:  <br /> flag 可以用 `\|` 运算进行赋值,表示开启某个属性，比如：<br /> - 非写接力 + 匿名:`flag= 0x1 \| 0x2 = 3`; <br /> - 匿名+设置共享内存属性为CacheCoherent:`flag = 0x2 \| 0x4 = 6`  <br /> - 非写接力+匿名+设置共享内存属性为CacheCoherent:`flag = 0x1 \| 0x2 \| 0x4 = 7` <br />- 其它属性组合, 使用 `flag \|= 对应标志位` 进行组合即可<br />  **flag其它取值说明**: <br /> 0：默认值，代表三个标志位对应的属性都不选择 |
| region               | IN     | 使用共享内存的节点范围，可选参数；`NULL` 表示取集群中全量节点                       |
| provider             | IN     | 资源提供方节点范围，`NULL` 表示不指定                 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description      |
| ------------------------------------ | ---------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针              |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name或者size参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败      |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过     |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在          |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时      |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误      |

**附注 NOTES**

`affinity_socket_id` 需要是有效的 CPU socket 标识。

`region` 内的节点必须能够通过公共节点直连。

算法决策借出节点；指定资源提供方时从中选择，没有指定时从 `region` 中选择；确保所有节点均能使用共享内存。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    ubs_mem_nodes_t region = {
        .node_cnt = 2,
        .slot_ids = {1, 2}
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_create_with_affinity("demo_shm", 4ULL * 1024ULL * 1024ULL, 0, usr_info, 0, &region, NULL);
    if (ret != UBS_SUCCESS) {
        perror("create shm with affinity failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_create\_with\_lender

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_create_with_lender(const char *name, uint8_t usr_info[32], uint64_t flag,
                                       const ubs_mem_nodes_t *region, const ubs_mem_lender_t *lender);
```

**描述 DESCRIPTION**

指定借出方创建共享形态的远端内存。

**参数 PARAMETERS**

| name      | IN/OUT | description                |
| --------- | ------ | -------------------------- |
| name      | IN     | 借用标识<br>name最大长度48字节, 含结尾字符\0<br>name仅可包括大小写字母、数字、"."、":"、"-"以及"_"<br>name全局保持唯一性 |
| usr\_info | IN     | 调用方私有数据，UBSE只负责保存，get时原样返回 |
| flag      | IN     | 额外的内存借用属性，目前支持写接力、自动清理提供方和设置共享内存属性为CacheCoherent（按位组合，每一个二进制位表示一种独立属性）；<br /> **可用标志位定义如下**：<br /> `0x1`: 非写接力 <br />`0x2`: 匿名内存，共享内存没有使用方时，后台对账会自动清理 <br /> `0x4`: 设置共享内存属性为CacheCoherent (默认为NonCacheCoherent)  <br /> **flag使用说明(flag为十进制数)**:  <br /> flag 可以用 `\|` 运算进行赋值,表示开启某个属性，比如：<br /> - 非写接力 + 匿名:`flag= 0x1 \| 0x2 = 3`; <br /> - 匿名+设置共享内存属性为CacheCoherent:`flag = 0x2 \| 0x4 = 6`  <br /> - 非写接力+匿名+设置共享内存属性为CacheCoherent:`flag = 0x1 \| 0x2 \| 0x4 = 7` <br />- 其它属性组合, 使用 `flag \|= 对应标志位` 进行组合即可<br />  **flag其它取值说明**: <br /> 0：默认值，代表三个标志位对应的属性都不选择 |
| region    | IN     | 使用共享内存的节点范围，可选参数；`NULL` 表示取集群中全量节点           |
| lender    | IN     | 指定借出节点数据                   |

- 数据结构说明

```c
typedef struct {
    uint64_t lender_size; // 借出内存大小, 单位Byte, 取值范围大于等于4*1024*1024
    uint32_t slot_id;     // 节点唯一标识, 采用slotid, 与lcne保持一致
    uint32_t socket_id;   // socket id
    uint32_t numa_id;     // 节点中的numa id
    uint32_t port_id;     // 指定链路借用
} ubs_mem_lender_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | 参数超出范围       |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_EXISTED            | 借用关系已存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**附注 NOTES**

`region` 内的节点必须能够通过公共节点直连。

借出节点由 `lender` 明确指定，不再从 `region` 自动选择；`lender` 参数需要满足当前硬件拓扑合法性。

`ubs_mem_lender_t` 结构体内部字段支持以下赋值，推荐无效值时填 `UINT32_MAX`：

| lender\_size(必传) | slot\_id(必传) | socket\_id(可选) | numa\_id(可选) | port\_id(可选) | 预期结果                |
| ---------------- | ------------ | -------------- | ------------ | ------------ | ------------------- |
| √                | √            | <br />         | <br />       | <br />       | 根据slot\_id决策        |
| √                | √            | √              | <br />       | <br />       | 根据socket\_id决策      |
| √                | √            | <br />         | √            | <br />       | 根据numa\_id决策        |
| √                | √            | <br />         | <br />       | √            | 不支持该格式              |
| √                | √            | √              | √            | <br />       | 校验合法性, 根据numa\_id决策 |
| √                | √            | <br />         | √            | √            | 根据numa\_id决策        |
| √                | √            | √              | <br />       | √            | 根据socket\_id决策      |
| √                | √            | √              | √            | √            | 校验合法性, 根据numa\_id决策 |

合法性校验：对应关系是否符合硬件环境，校验失败则借用失败。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdint.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN] = {0};
    ubs_mem_nodes_t region = {
        .node_cnt = 2,
        .slot_ids = {1, 2}
    };
    ubs_mem_lender_t lender = {
        .slot_id = 2,
        .numa_id = 1,
        .socket_id = UINT32_MAX,
        .port_id = UINT32_MAX,
        .lender_size = 128ULL * 1024ULL * 1024ULL
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_create_with_lender("demo_shm", usr_info, 0, &region, &lender);
    if (ret != UBS_SUCCESS) {
        perror("create shm with lender failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_attach

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_attach(const char *name, const ubs_mem_fd_owner_t *owner, mode_t mode,
                           ubs_mem_shm_desc_t **shm_desc);
```

**描述 DESCRIPTION**

导入共享形态的远端内存。

**参数 PARAMETERS**

| name      | IN/OUT | description                                                               |
| --------- | ------ | ------------------------------------------------------------------------- |
| name      | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name全局保持唯一性 |
| owner     | IN     | 内存资源属主信息，可选参数，`NULL` 不关注该字段                                               |
| mode      | IN     | 内存资源访问权限，可选参数，`0` 不关注该字段                                                  |
| shm\_desc | OUT    | 内存描述信息，调用成功后需要使用 `free` 接口主动释放内存                                          |

- 数据结构说明

```c
#define UBS_MEM_MAX_MEMID_NUM 2048
#define UBS_MEM_MAX_NAME_LENGTH 48
#define UBS_MEM_MAX_USR_INFO_LEN 32

typedef struct {
    uint32_t memid_cnt;                     // 导出的内存块数量
    uint64_t memids[UBS_MEM_MAX_MEMID_NUM]; // 内存块标识信息，对应设备路径格式为 /dev/obmm_shmdev<memid>
    ubs_topo_node_t import_node;            // 借入节点, 其中ips字段无效, 需通过topo接口获取
    ubs_mem_stage mem_stage;                // 内存状态
} ubs_mem_shm_import_desc_t;

typedef struct {
    char name[UBS_MEM_MAX_NAME_LENGTH];     // 借用标识
    uint64_t mem_size;                      // 借用大小
    size_t unit_size;                       // 芯片表项拆分粒度, 单位Byte
    ubs_topo_node_t export_node;            // 借出节点, 其中ips字段无效, 需通过topo接口获取
    uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN]; // 调用方私有数据
    uint32_t import_desc_cnt;               // 导入内存描述符信息的数量
    ubs_mem_stage mem_stage;                // 内存状态
    ubs_mem_shm_import_desc_t *import_desc; // 导入内存描述符信息
} ubs_mem_shm_desc_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_SHM\_NO\_CREATE    | 共享内存未创建      |
| UBS\_ENGINE\_ERR\_CREATING           | 正在创建过程中      |
| UBS\_ENGINE\_ERR\_DELETING           | 正在删除过程中      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能导入资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_fd_owner_t owner = {
        .uid = getuid(),
        .gid = getgid(),
        .pid = getpid()
    };
    ubs_mem_shm_desc_t *shm_desc = NULL;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_attach("demo_shm", &owner, 0666, &shm_desc);
    if (ret != UBS_SUCCESS) {
        perror("attach shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(shm_desc);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_get(const char *name, ubs_mem_shm_desc_t **shm_desc);
```

**描述 DESCRIPTION**

查询指定共享形态远端内存。

**参数 PARAMETERS**

| name      | IN/OUT | description                                                                       |
| --------- | ------ |-----------------------------------------------------------------------------------|
| name      | IN     | 借用标识，name最大长度48字节，含结尾字符 `\0`<br>name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br>name全局保持唯一性 |
| shm\_desc | OUT    | 借用形成的远端共享内存信息，调用成功后需要使用 `free` 接口主动释放内存                                           |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_shm_desc_t *shm_desc = NULL;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_get("demo_shm", &shm_desc);
    if (ret != UBS_SUCCESS) {
        perror("get shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(shm_desc);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_list

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_list(ubs_mem_shm_desc_t **shm_descs, uint32_t *shm_desc_cnt);
```

**描述 DESCRIPTION**

查询共享形态远端内存列表。

**参数 PARAMETERS**

| name           | IN/OUT | description                          |
| -------------- | ------ |--------------------------------------|
| shm\_descs     | OUT    | 共享内存描述信息数组，调用成功后需要使用 `free` 接口主动释放内存 |
| shm\_desc\_cnt | OUT    | 共享内存描述信息数组中的元素个数，范围 `[0, 2000]`      |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | 参数超出范围       |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_shm_desc_t *shm_descs = NULL;
    uint32_t shm_desc_cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_list(&shm_descs, &shm_desc_cnt);
    if (ret != UBS_SUCCESS) {
        perror("list shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(shm_descs);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_list\_with\_prefix

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_list_with_prefix(const char *name_prefix, ubs_mem_shm_desc_t **shm_descs, uint32_t *shm_desc_cnt);
```

**描述 DESCRIPTION**

查询指定借用标识前缀的共享形态远端内存，最多查询到2000条借用内存。

**参数 PARAMETERS**

| name           | IN/OUT | description                                                       |
| -------------- | ------ |-------------------------------------------------------------------|
| name\_prefix   | IN     | 指定借用标识前缀，最大长度48字节，含结尾字符 `\0`<br />仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_` |
| shm\_descs     | OUT    | 共享内存描述信息数组，调用成功后需要使用 `free` 接口主动释放内存                              |
| shm\_desc\_cnt | OUT    | 共享内存描述信息数组中的元素个数，范围 `[0, 2000]`                                   |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description        |
| ------------------------------------ | ------------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针                |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name\_prefix参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败        |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过       |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在            |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时        |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误        |

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_shm_desc_t *shm_descs = NULL;
    uint32_t shm_desc_cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_list_with_prefix("demo", &shm_descs, &shm_desc_cnt);
    if (ret != UBS_SUCCESS) {
        perror("list shm with prefix failed");
        ubs_engine_client_finalize();
        return -1;
    }

    free(shm_descs);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_detach

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_detach(const char *name);
```

**描述 DESCRIPTION**

删除导入共享形态的远端内存。

**参数 PARAMETERS**

| name | IN/OUT | description                                                               |
| ---- | ------ | ------------------------------------------------------------------------- |
| name | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name全局保持唯一性 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description   |
| ------------------------------------ | ------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针           |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围    |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败   |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过  |
| UBS\_ENGINE\_ERR\_SHM\_NO\_ATTACH    | 共享内存未导入       |
| UBS\_ENGINE\_ERR\_SHM\_ATTACHING     | 正在导入共享内存过程中   |
| UBS\_ENGINE\_ERR\_SHM\_DETACHING     | 正在删除导入共享内存过程中 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时   |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误   |

**约束 CONSTRAINTS**

当前只支持CPU节点

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_detach("demo_shm");
    if (ret != UBS_SUCCESS) {
        perror("detach shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_delete

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_delete(const char *name);
```

**描述 DESCRIPTION**

删除指定共享形态远端内存。该接口只设置删除标记，等到所有 attach 都解除之后才删除。

**参数 PARAMETERS**

| name | IN/OUT | description                                                               |
| ---- | ------ | ------------------------------------------------------------------------- |
| name | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name全局保持唯一性 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_CREATING           | 正在创建过程中      |
| UBS\_ENGINE\_ERR\_DELETING           | 正在删除过程中      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

当前只支持CPU节点

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

对于异常场景如username、uid改变或者用户被删除，ubse提供cli命令删除内存能力,具体请参考《[ubse_cli_user_guide.md](ubse_cli_user_guide.md)》文档。

**附注 NOTES**

除了 `UBS_SUCCESS` 外，以下返回值可以视为删除成功：

- `UBS_ENGINE_ERR_NOT_EXIST` 表示借用关系不存在，无需重复删除。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_delete("demo_shm");
    if (ret != UBS_SUCCESS) {
        perror("delete shm failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_fault\_get

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_fault_get(const char *name, ubs_mem_memids_fault_t *fault);
```

**描述 DESCRIPTION**

查询指定共享远端内存的状态。

**参数 PARAMETERS**

| name  | IN/OUT | description                                                               |
| ----- | ------ | ------------------------------------------------------------------------- |
| name  | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_`<br />name全局保持唯一性 |
| fault | OUT    | 内存块的健康状态                                                                  |

- 数据结构说明

```c
typedef enum {
    UB_MEM_ATOMIC_DATA_ERR = 0,
    UB_MEM_READ_DATA_ERR,
    UB_MEM_FLOW_POISON,
    UB_MEM_FLOW_READ_AUTH_POISON,
    UB_MEM_FLOW_READ_AUTH_RESPERR,
    UB_MEM_TIMEOUT_POISON,
    UB_MEM_TIMEOUT_RESPERR,
    UB_MEM_READ_DATA_POISON,
    UB_MEM_READ_DATA_RESPERR,
    MAR_NOPORT_VLD_INT_ERR, // 无物理地址
    MAR_FLUX_INT_ERR,
    MAR_WITHOUT_CXT_ERR,
    RSP_BKPRE_OVER_TIMEOUT_ERR, // 无物理地址
    MAR_NEAR_AUTH_FAIL_ERR,
    MAR_FAR_AUTH_FAIL_ERR,
    MAR_TIMEOUT_ERR,
    MAR_ILLEGAL_ACCESS_ERR,
    REMOTE_READ_DATA_ERR_OR_WRITE_RESPONSE_ERR,
    MEM_EXPORT_FAULT,
    MEM_LINK_DOWN,
    MEM_LINK_UP,
    UB_MEM_HEALTHY = 1000, // 无故障
} ubs_mem_fault_type_t;

#define UBS_MEM_MAX_MEMID_NUM 2048

typedef struct {
    uint32_t memid_cnt;                                       // 导出的内存块数量
    uint64_t memids[UBS_MEM_MAX_MEMID_NUM];                   // 导出内存块标识信息
    ubs_mem_fault_type_t memid_status[UBS_MEM_MAX_MEMID_NUM]; // 内存块的健康状态，与memids一一对应
} ubs_mem_memids_fault_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | name参数超出范围   |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 借用关系不存在      |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

ubse自动识别该接口调用方是否为资源管理者，只有管理者能查看资源

资源管理者确定时机：创建资源时UBSE自动确定和记录管理者（使用OS的username/uid标识）

管理者身份识别原则：能够获取username，则使用username；无法获取username，则使用uid

不同节点的用户名需要相同，否则节点间无法进行内存管理动作

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

int main(void)
{
    int32_t ret;
    ubs_mem_memids_fault_t fault_info;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_fault_get("demo_shm", &fault_info);
    if (ret != UBS_SUCCESS) {
        perror("get shm fault failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_shm\_fault\_register

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_shm_fault_register(ubs_mem_shm_fault_handler handler);
```

**描述 DESCRIPTION**

客户端订阅共享内存故障事件。

**参数 PARAMETERS**

| name    | IN/OUT | description             |
| ------- | ------ | ----------------------- |
| handler | IN     | 共享内存故障事件响应处理函数，不允许为NULL |

**注册函数返回值 RETURN VALUE**

成功返回 `0`，失败返回非 `0`。

**回调函数类型**

```c
typedef int32_t (*ubs_mem_shm_fault_handler)(const char *name, uint64_t memid, ubs_mem_fault_type_t type);
```

**回调函数参数**

| name  | IN/OUT | description                          |
| ----- | ------ | ------------------------------------ |
| name  | IN     | 发生故障的共享内存借用标识                        |
| memid | IN     | 发生故障的内存块标识信息                         |
| type  | IN     | 内存块故障类型，详见 `ubs_mem_fault_type_t` 枚举 |

```c
typedef enum {
    UB_MEM_ATOMIC_DATA_ERR = 0,
    UB_MEM_READ_DATA_ERR,
    UB_MEM_FLOW_POISON,
    UB_MEM_FLOW_READ_AUTH_POISON,
    UB_MEM_FLOW_READ_AUTH_RESPERR,
    UB_MEM_TIMEOUT_POISON,
    UB_MEM_TIMEOUT_RESPERR,
    UB_MEM_READ_DATA_POISON,
    UB_MEM_READ_DATA_RESPERR,
    MAR_NOPORT_VLD_INT_ERR,
    MAR_FLUX_INT_ERR,
    MAR_WITHOUT_CXT_ERR,
    RSP_BKPRE_OVER_TIMEOUT_ERR,
    MAR_NEAR_AUTH_FAIL_ERR,
    MAR_FAR_AUTH_FAIL_ERR,
    MAR_TIMEOUT_ERR,
    MAR_ILLEGAL_ACCESS_ERR,
    REMOTE_READ_DATA_ERR_OR_WRITE_RESPONSE_ERR,
    MEM_EXPORT_FAULT,
    MEM_LINK_DOWN,
    MEM_LINK_UP,
    UB_MEM_HEALTHY = 1000,
} ubs_mem_fault_type_t;
```

**回调函数返回值 RETURN VALUE**

回调处理成功请返回`0`，失败返回非 `0`。

**附注 NOTES**

回调函数需要由调用方自行保证线程安全。

故障事件广播下发给所有已注册该事件的客户端（不区分用户）。调用方需自行甄别收到的故障内存是否属于本用户；建议同一用户仅在一个进程注册，多进程注册时各进程需自行甄别故障内存是否属于本进程借用。

服务端检测断链事件自动清理注册监听，不再提供注销接口。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

static volatile int g_running = 1;

static void signal_handler(int sig)
{
    (void)sig;
    g_running = 0;
}

int32_t shm_fault_handler(const char *name, uint64_t memid, ubs_mem_fault_type_t type)
{
    printf("receive shm fault event, name=%s, memid=%lu, type=%d\n", name, memid, type);
    return 0;
}

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_shm_fault_register(shm_fault_handler);
    if (ret != 0) {
        perror("register shm fault handler failed");
        ubs_engine_client_finalize();
        return -1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    printf("shm fault handler registered, waiting for events... (press Ctrl+C to exit)\n");
    while (g_running) {
        pause();
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_fault\_register

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_fd_fault_register(ubs_mem_fd_fault_handler handler);
```

**描述 DESCRIPTION**

客户端订阅Fd内存故障事件。

**参数 PARAMETERS**

| name    | IN/OUT | description              |
| ------- | ------ | ------------------------ |
| handler | IN     | fd内存故障事件响应处理函数，不允许为NULL |

**注册函数返回值 RETURN VALUE**

成功返回 `0`，失败返回非 `0`。

**回调函数类型**

```c
typedef int32_t (*ubs_mem_fd_fault_handler)(const char *name, uint64_t memid, ubs_mem_fault_type_t type);
```

**回调函数参数**

| name  | IN/OUT | description                          |
| ----- | ------ | ------------------------------------ |
| name  | IN     | 发生故障的fd内存借用标识                        |
| memid | IN     | 发生故障的内存块标识信息                         |
| type  | IN     | 内存块故障类型，详见 `ubs_mem_fault_type_t` 枚举 |

```c
typedef enum {
    UB_MEM_ATOMIC_DATA_ERR = 0,
    UB_MEM_READ_DATA_ERR,
    UB_MEM_FLOW_POISON,
    UB_MEM_FLOW_READ_AUTH_POISON,
    UB_MEM_FLOW_READ_AUTH_RESPERR,
    UB_MEM_TIMEOUT_POISON,
    UB_MEM_TIMEOUT_RESPERR,
    UB_MEM_READ_DATA_POISON,
    UB_MEM_READ_DATA_RESPERR,
    MAR_NOPORT_VLD_INT_ERR,
    MAR_FLUX_INT_ERR,
    MAR_WITHOUT_CXT_ERR,
    RSP_BKPRE_OVER_TIMEOUT_ERR,
    MAR_NEAR_AUTH_FAIL_ERR,
    MAR_FAR_AUTH_FAIL_ERR,
    MAR_TIMEOUT_ERR,
    MAR_ILLEGAL_ACCESS_ERR,
    REMOTE_READ_DATA_ERR_OR_WRITE_RESPONSE_ERR,
    MEM_EXPORT_FAULT,
    MEM_LINK_DOWN,
    MEM_LINK_UP,
    UB_MEM_HEALTHY = 1000,
} ubs_mem_fault_type_t;
```

**回调函数返回值 RETURN VALUE**

回调处理成功请返回`0`，失败返回非 `0`。

**附注 NOTES**

回调函数需要由调用方自行保证线程安全。

故障事件广播下发给所有已注册该事件的客户端（不区分用户）。调用方需自行甄别收到的故障内存是否属于本用户；建议同一用户仅在一个进程注册，多进程注册时各进程需自行甄别故障内存是否属于本进程借用。

服务端检测断链事件自动清理注册监听，不再提供注销接口。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

static volatile int g_running = 1;

static void signal_handler(int sig)
{
    (void)sig;
    g_running = 0;
}

int32_t fd_fault_handler(const char *name, uint64_t memid, ubs_mem_fault_type_t type)
{
    printf("receive fd fault event, name=%s, memid=%lu, type=%d\n", name, memid, type);
    return 0;
}

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_fd_fault_register(fd_fault_handler);
    if (ret != 0) {
        perror("register fd fault handler failed");
        ubs_engine_client_finalize();
        return -1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    printf("fd fault handler registered, waiting for events... (press Ctrl+C to exit)\n");
    while (g_running) {
        pause();
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_numa\_fault\_register

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_mem.h>
int32_t ubs_mem_numa_fault_register(ubs_mem_numa_fault_handler handler);
```

**描述 DESCRIPTION**

客户端订阅Numa内存故障事件。

**参数 PARAMETERS**

| name    | IN/OUT | description                |
| ------- | ------ | -------------------------- |
| handler | IN     | numa内存故障事件响应处理函数，不允许为NULL |

**注册函数返回值 RETURN VALUE**

成功返回 `0`，失败返回非 `0`。

**回调函数类型**

```c
typedef int32_t (*ubs_mem_numa_fault_handler)(const char *name, uint64_t numaid, ubs_mem_fault_type_t type);
```

**回调函数参数**

| name   | IN/OUT | description                          |
| ------ | ------ | ------------------------------------ |
| name   | IN     | 发生故障的numa内存借用标识                     |
| numaid | IN     | 发生故障的远端numa对应的numaid                |
| type   | IN     | 内存块故障类型，详见 `ubs_mem_fault_type_t` 枚举 |

```c
typedef enum {
    UB_MEM_ATOMIC_DATA_ERR = 0,
    UB_MEM_READ_DATA_ERR,
    UB_MEM_FLOW_POISON,
    UB_MEM_FLOW_READ_AUTH_POISON,
    UB_MEM_FLOW_READ_AUTH_RESPERR,
    UB_MEM_TIMEOUT_POISON,
    UB_MEM_TIMEOUT_RESPERR,
    UB_MEM_READ_DATA_POISON,
    UB_MEM_READ_DATA_RESPERR,
    MAR_NOPORT_VLD_INT_ERR,
    MAR_FLUX_INT_ERR,
    MAR_WITHOUT_CXT_ERR,
    RSP_BKPRE_OVER_TIMEOUT_ERR,
    MAR_NEAR_AUTH_FAIL_ERR,
    MAR_FAR_AUTH_FAIL_ERR,
    MAR_TIMEOUT_ERR,
    MAR_ILLEGAL_ACCESS_ERR,
    REMOTE_READ_DATA_ERR_OR_WRITE_RESPONSE_ERR,
    MEM_EXPORT_FAULT,
    MEM_LINK_DOWN,
    MEM_LINK_UP,
    UB_MEM_HEALTHY = 1000,
} ubs_mem_fault_type_t;
```

**回调函数返回值 RETURN VALUE**

回调处理成功请返回`0`，失败返回非 `0`。

**附注 NOTES**

回调函数需要由调用方自行保证线程安全。

故障事件广播下发给所有已注册该事件的客户端（不区分用户）。调用方需自行甄别收到的故障内存是否属于本用户；建议同一用户仅在一个进程注册，多进程注册时各进程需自行甄别故障内存是否属于本进程借用。

已上报故障的numaId对应内存及时删除，该numaId可能被后续借用再次使用。

服务端检测断链事件自动清理注册监听，不再提供注销接口。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <ubs_engine.h>
#include <ubs_engine_mem.h>

static volatile int g_running = 1;

static void signal_handler(int sig)
{
    (void)sig;
    g_running = 0;
}

int32_t numa_fault_handler(const char *name, uint64_t numaid, ubs_mem_fault_type_t type)
{
    printf("receive numa fault event, name=%s, numaid=%lu, type=%d\n", name, numaid, type);
    return 0;
}

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (ret != UBS_SUCCESS) {
        perror("init failed");
        return -1;
    }

    ret = ubs_mem_numa_fault_register(numa_fault_handler);
    if (ret != 0) {
        perror("register numa fault handler failed");
        ubs_engine_client_finalize();
        return -1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    printf("numa fault handler registered, waiting for events... (press Ctrl+C to exit)\n");
    while (g_running) {
        pause();
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_mem\_fd\_get\_memid\_by\_import

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
int32_t ubs_mem_fd_get_memid_by_import(const char *name, uint64_t import_memid, ubs_mem_export_memid_t *mem_info);
```

**描述 DESCRIPTION**

在导入节点指定资源名和导入memId, 查询fd形态的远端内存memId

**参数 PARAMTERS**

| name                       | IN/OUT | description                                                 |
| -------------------------- | ------ | ----------------------------------------------------------- |
| name                       | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_` |
| import\_memid              | IN     | 导入memId                                                     |
| ubs\_mem\_export\_memid\_t | OUT    | 导出信息的数据结构，包含export\_slot\_id、 export\_memid                 |
| <br />                     | <br /> | <br />                                                      |

- 数据结构说明

```c
 typedef struct {
  uint32_t export_slot_id;                                  // 导出节点的id
  uint64_t export_memid;                                    // 导出内存块标识信息
 } ubs_mem_export_memid_t;
 
```

**返回值 RETURN VALUE**

返回`UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                               | Description     |
| ----------------------------------- | --------------- |
| UBS\_ERR\_NULL\_POINTER             | 空指针             |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ERR\_INVALID\_ARG              | 参数无效            |
| UBS_ENGINE_ERR_CONNECTION_FAILED        | 连接UBSE服务端失败     |
| UBS_ENGINE_ERR_AUTH_FAILED              | UBSE服务端鉴权不通过    |
| UBS\_ENGINE\_ERR\_NOT\_EXIST        | 借用关系不存在         |
| UBS\_ENGINE\_ERR\_CREATING          | 资源正在创建中         |
| UBS\_ENGINE\_ERR\_DELETING          | 资源正在删除中         |
| UBS\_ENGINE\_ERR\_EXPORT\_LEDGERING | 导出节点对账中、调用方进行重试 |
| UBS_ENGINE_ERR_TIMEOUT                  | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL                 | UBSE服务端内部错误     |

**附注 NOTES**

无

**样例 EXAMPLES**

```c
#include <stdint.h>
#include <stdio.h>
#include <ubs_engine_mem.h>
static void ubs_mem_fd_get_memid_by_import(void)
{
    
    printf("=== ubs_mem_fd_get_memid_by_import_example ===\n");
    char *name = "fd_name_test";
    uint64_t import_memid = 9;
    ubs_mem_export_memid_t mem_info;
    int ret = ubs_mem_fd_get_memid_by_import(name, import_memid, &mem_info);
    if (ret != 0) {
        printf("ubs_mem_fd_get_memid_by_import failed, ret=%d\n", ret);
    } else {
        printf("ubs_mem_fd_get_memid_by_import success, export_slot_id=%u, export_memid=%lu\n",
               mem_info.export_slot_id, mem_info.export_memid);
    }
}
```

### ubs\_mem\_numa\_get\_memid\_by\_import

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
int32_t ubs_mem_numa_get_memid_by_import(const char *name, uint64_t import_memid, ubs_mem_export_memid_t *mem_info);
```

**描述 DESCRIPTION**

在导入节点指定资源名和导入memId, 查询numa形态的远端内存memId

**参数 PARAMTERS**

| name                       | IN/OUT | description                                                 |
| -------------------------- | ------ | ----------------------------------------------------------- |
| name                       | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_` |
| import\_memid              | IN     | 导入memId                                                     |
| ubs\_mem\_export\_memid\_t | OUT    | 导出信息的数据结构，包含export\_slot\_id、 export\_memid                 |

- 数据结构说明

```c
 typedef struct {
  uint32_t export_slot_id;                                  // 导出节点的id
  uint64_t export_memid;                                    // 导出内存块标识信息
 } ubs_mem_export_memid_t;
 
```

**返回值 RETURN VALUE**

返回`UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                               | Description     |
| ----------------------------------- | --------------- |
| UBS\_ERR\_NULL\_POINTER             | 空指针             |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ERR\_INVALID\_ARG              | 参数无效            |
| UBS_ENGINE_ERR_CONNECTION_FAILED        | 连接UBSE服务端失败     |
| UBS_ENGINE_ERR_AUTH_FAILED              | UBSE服务端鉴权不通过    |
| UBS\_ENGINE\_ERR\_NOT\_EXIST        | 借用关系不存在         |
| UBS\_ENGINE\_ERR\_CREATING          | 资源正在创建中         |
| UBS\_ENGINE\_ERR\_DELETING          | 资源正在删除中         |
| UBS\_ENGINE\_ERR\_EXPORT\_LEDGERING | 导出节点对账中、调用方进行重试 |
| UBS_ENGINE_ERR_TIMEOUT                  | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL                 | UBSE服务端内部错误     |

**附注 NOTES**

无

**样例 EXAMPLES**

```c
#include <stdint.h>
#include <stdio.h>
#include <ubs_engine_mem.h>
static void ubs_mem_numa_get_memid_by_import(void)
{
    
    printf("=== ubs_mem_numa_get_memid_by_import_example ===\n");
    char *name = "numa_name_test";
    uint64_t import_memid = 9;
    ubs_mem_export_memid_t mem_info;
    int ret = ubs_mem_numa_get_memid_by_import(name, import_memid, &mem_info);
    if (ret != 0) {
        printf("ubs_mem_numa_get_memid_by_import failed, ret=%d\n", ret);
    } else {
        printf("ubs_mem_numa_get_memid_by_import success, export_slot_id=%u, export_memid=%lu\n",
               mem_info.export_slot_id, mem_info.export_memid);
    }
}
 
```

### ubs\_mem\_shm\_get\_memid\_by\_import

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
int32_t ubs_mem_shm_get_memid_by_import(const char *name, uint64_t import_memid, ubs_mem_export_memid_t *mem_info);
```

**描述 DESCRIPTION**

在导入节点指定资源名和导入memId, 查询shm形态的远端内存memId

**参数 PARAMTERS**

| name                       | IN/OUT | description                                                 |
| -------------------------- | ------ | ----------------------------------------------------------- |
| name                       | IN     | 借用标识，最大长度48字节，含结尾字符 `\0`<br />name仅可包括大小写字母、数字、`.`、`:`、`-` 以及 `_` |
| import\_memid              | IN     | 导入memId                                                     |
| ubs\_mem\_export\_memid\_t | OUT    | 导出信息的数据结构，包含export\_slot\_id、 export\_memid                 |

- 数据结构说明

```c
 typedef struct {
  uint32_t export_slot_id;                                  // 导出节点的id
  uint64_t export_memid;                                    // 导出内存块标识信息
 } ubs_mem_export_memid_t;
 
```

**返回值 RETURN VALUE**

返回`UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                               | Description     |
| ----------------------------------- | --------------- |
| UBS\_ERR\_NULL\_POINTER             | 空指针             |
| UBS\_ERR\_NOT\_SUPPORTED           | 当前服务不支持对应内存特性 |
| UBS\_ERR\_INVALID\_ARG              | 参数无效            |
| UBS_ENGINE_ERR_CONNECTION_FAILED        | 连接UBSE服务端失败     |
| UBS_ENGINE_ERR_AUTH_FAILED              | UBSE服务端鉴权不通过    |
| UBS\_ENGINE\_ERR\_NOT\_EXIST        | 借用关系不存在         |
| UBS\_ENGINE\_ERR\_CREATING          | 资源正在创建中         |
| UBS\_ENGINE\_ERR\_DELETING          | 资源正在删除中         |
| UBS\_ENGINE\_ERR\_EXPORT\_LEDGERING | 导出节点对账中、调用方进行重试 |
| UBS_ENGINE_ERR_TIMEOUT              | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL             | UBSE服务端内部错误     |

**附注 NOTES**

无

**样例 EXAMPLES**

```c
#include <stdint.h>
#include <stdio.h>
#include <ubs_engine_mem.h>
static void ubs_mem_shm_get_memid_by_import(void)
{
    
    printf("=== ubs_mem_shm_get_memid_by_import_example ===\n");
    char *name = "shm_name_test";
    uint64_t import_memid = 9;
    ubs_mem_export_memid_t mem_info;
    int ret = ubs_mem_shm_get_memid_by_import(name, import_memid, &mem_info);
    if (ret != 0) {
        printf("ubs_mem_shm_get_memid_by_import failed, ret=%d\n", ret);
    } else {
        printf("ubs_mem_shm_get_memid_by_import success, export_slot_id=%u, export_memid=%lu\n",
               mem_info.export_slot_id, mem_info.export_memid);
    }
}
```

## libubse urma

### ubs_urma_dev_get

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_dev_get(ubs_urma_dev_t **urma_devices, uint32_t *urma_cnt);
```

**描述 DESCRIPTION**

查询系统中所有可用的 URMA 设备信息，返回设备列表，包括设备名称、健康状态和硬件资源 ID 等信息。

**参数 PARAMETERS**

| name          | IN/OUT | 描述                                         |
|---------------|--------|----------------------------------------------|
| urma_devices  | OUT    | URMA 设备信息数组指针，调用成功后需用 free() 释放 |
| urma_cnt      | OUT    | 返回的 URMA 设备数量                           |

- 数据结构说明

```c
#define UBS_URMA_NAME_MAX 32 // URMA设备名称最大长度（含结束符）

typedef struct {
    char name[UBS_URMA_NAME_MAX]; // 设备名称
    uint32_t healthy;             // 端口可用状态：0-可用，1-不可用
    uint64_t hw_res_id;           // 硬件资源 ID
} ubs_urma_dev_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ERR_NULL_POINTER             | 空指针              |
| UBS_ERR_NOT_SUPPORTED          | 当前服务不支持URMA特性 |
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

暂无

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，查询URMA设备信息。

```c
#include <stdio.h>
#include <stdlib.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    uint32_t urma_cnt = 0;
    ubs_urma_dev_t *urma_devices = NULL;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    ret = ubs_urma_dev_get(&urma_devices, &urma_cnt);
    if (UBS_SUCCESS != ret) {
        perror("get urma devices failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    for (uint32_t i = 0; i < urma_cnt; i++) {
        printf("URMA device: %s, healthy: %u\n", urma_devices[i].name, urma_devices[i].healthy);
    }

    free(urma_devices);
    ubs_engine_client_finalize();

    return 0;
}
```

### ubs_urma_dev_alloc

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_dev_alloc(const char *name, ubs_urma_dev_info_t *dev_info);
```

**描述 DESCRIPTION**

分配指定的 URMA 设备资源，返回设备的路径信息，包括 bonding 路径、EID 和 FE 路径等。

**参数 PARAMETERS**

| name     | IN/OUT | 描述                                         |
|----------|--------|----------------------------------------------|
| name     | IN     | URMA 设备名称，长度不超过 32 字节              |
| dev_info | IN/OUT | 分配的 URMA 设备路径信息，调用方需预先申请内存  |

- 数据结构说明

```c
#define UBS_URMA_NAME_MAX        32  // URMA设备名称最大长度（含结束符）
#define UBS_MAX_URMA_PATH_LENGTH 64  // URMA路径最大长度（含结束符）
#define UBS_FE_PATH_NUM          2   // FE路径数量

typedef struct {
    char bonding_path[UBS_MAX_URMA_PATH_LENGTH];                // Bonding 路径
    char bonding_eid[UBS_MAX_URMA_PATH_LENGTH];                 // Bonding EID
    char fe_path[UBS_FE_PATH_NUM][UBS_MAX_URMA_PATH_LENGTH];   // FE 路径数组
} ubs_urma_dev_info_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ERR_NULL_POINTER             | 空指针              |
| UBS_ERR_NOT_SUPPORTED          | 当前服务不支持URMA特性 |
| UBS_ENGINE_ERR_OUT_OF_RANGE      | name参数超出范围     |
| UBS_ENGINE_ERR_NOT_EXIST         | URMA设备不存在       |
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

- `dev_info` 参数需由调用方预先申请内存
- 设备名称长度不能超过 32 字节

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，分配指定的URMA设备。

```c
#include <stdio.h>
#include <string.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    ubs_urma_dev_info_t dev_info;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    memset(&dev_info, 0, sizeof(dev_info));
    ret = ubs_urma_dev_alloc("urma0", &dev_info);
    if (UBS_SUCCESS != ret) {
        perror("alloc urma device failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("bonding_path: %s\n", dev_info.bonding_path);
    printf("bonding_eid: %s\n", dev_info.bonding_eid);

    ubs_engine_client_finalize();

    return 0;
}
```

### ubs_urma_dev_free

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_dev_free(const char *name);
```

**描述 DESCRIPTION**

释放指定的 URMA 设备资源，使其可以被其他进程重新分配使用。

**参数 PARAMETERS**

| name | IN/OUT | 描述                          |
|------|--------|-------------------------------|
| name | IN     | URMA 设备名称，长度不超过 32 字节 |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ERR_NULL_POINTER             | 空指针              |
| UBS_ERR_NOT_SUPPORTED          | 当前服务不支持URMA特性 |
| UBS_ENGINE_ERR_OUT_OF_RANGE      | name参数超出范围     |
| UBS_ENGINE_ERR_NOT_EXIST         | URMA设备不存在       |
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

- 只能释放已分配的设备
- 设备名称长度不能超过 32 字节

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，分配并释放URMA设备。

```c
#include <stdio.h>
#include <string.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    ubs_urma_dev_info_t dev_info;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    memset(&dev_info, 0, sizeof(dev_info));
    ret = ubs_urma_dev_alloc("urma0", &dev_info);
    if (UBS_SUCCESS != ret) {
        perror("alloc urma device failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("bonding_path: %s\n", dev_info.bonding_path);
    printf("bonding_eid: %s\n", dev_info.bonding_eid);

    ret = ubs_urma_dev_free("urma0");
    if (UBS_SUCCESS != ret) {
        perror("free urma device failed.\n");
    }

    ubs_engine_client_finalize();

    return 0;
}
```

### ubs\_urma\_qos\_create

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_qos_create(const ubs_urma_qos_config_t* configs, uint32_t count);
```

**描述 DESCRIPTION**

设置URMA设备的ETS QoS配置，为指定优先级分配带宽资源。

**参数 PARAMETERS**

| name    | IN/OUT | 描述                                  |
|---------|--------|-------------------------------------|
| configs | IN     | QoS配置数组指针，包含优先级和带宽信息               |
| count   | IN     | 数组元素个数，有效范围 1-2                    |

- 数据结构说明

```c
#define UBS_URMA_QOS_CONFIG_MIN_COUNT 1 // QoS配置最小数量
#define UBS_URMA_QOS_CONFIG_MAX_COUNT 2 // QoS配置最大数量
#define UBS_URMA_QOS_PRIORITY_MAX 1     // QoS优先级最大值

typedef struct {
    uint32_t priority;  // 优先级，值为0或1
    uint32_t bandwidth; // 带宽，单位Gbps
} ubs_urma_qos_config_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ENGINE_ERR_INVALID_PARAM     | 参数错误：count不在1-2范围、优先级超过1、带宽为0、存在重复优先级 |
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_CONNECT_UBM_FAILED | 访问UBM接口失败 |
| UBS_ENGINE_ERR_URMA_QOS_EXIST | ETS优先级组已存在，请先删除现有配置 |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

- 配置数量必须在1-2之间
- 优先级值必须为0或1
- 不允许配置重复的优先级
- 带宽值必须为正整数（大于0），单位Gbps

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，创建单个优先级的QoS配置。

```c
#include <stdio.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    ubs_urma_qos_config_t config = {
        .priority = 0,
        .bandwidth = 10
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    ret = ubs_urma_qos_create(&config, 1);
    if (UBS_SUCCESS != ret) {
        perror("create qos failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("QoS config created successfully.\n");
    ubs_engine_client_finalize();

    return 0;
}
```

创建多个优先级的QoS配置：

```c
#include <stdio.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    ubs_urma_qos_config_t configs[2] = {
        {.priority = 0, .bandwidth = 10},
        {.priority = 1, .bandwidth = 20}
    };

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    ret = ubs_urma_qos_create(configs, 2);
    if (UBS_SUCCESS != ret) {
        perror("create qos failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("QoS configs created successfully.\n");
    ubs_engine_client_finalize();

    return 0;
}
```

### ubs\_urma\_qos\_delete

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_qos_delete(void);
```

**描述 DESCRIPTION**

清理所有ETS QoS配置，释放已分配的带宽资源。

**参数 PARAMETERS**

无

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_CONNECT_UBM_FAILED | 访问UBM接口失败 |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

暂无

**附注 NOTES**

暂无

**样例 EXAMPLES**

以下程序初始化UBSE客户端，删除所有QoS配置。

```c
#include <stdio.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    ret = ubs_urma_qos_delete();
    if (UBS_SUCCESS != ret) {
        perror("delete qos failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("QoS configs deleted successfully.\n");
    ubs_engine_client_finalize();

    return 0;
}
```

### ubs\_urma\_qos\_get

**库 LIBRARY**

**ubse 库** (`libubse.so`)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_urma.h>

uint32_t ubs_urma_qos_get(ubs_urma_qos_config_t** configs, uint32_t* count);
```

**描述 DESCRIPTION**

查询已创建的ETS QoS配置信息。

**参数 PARAMETERS**

| name    | IN/OUT | 描述                                         |
|---------|--------|----------------------------------------------|
| configs | OUT    | QoS配置数组指针，调用成功后需用 free() 释放 |
| count   | OUT    | 返回的QoS配置数量                           |

- 数据结构说明

```c
typedef struct {
    uint32_t priority;  // 优先级，值为0或1
    uint32_t bandwidth; // 带宽，单位Gbps
} ubs_urma_qos_config_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见`错误 ERRORS`

**错误 ERRORS**

| Error                            | Description        |
|----------------------------------|--------------------|
| UBS_ENGINE_ERR_CONNECTION_FAILED | 连接UBSE服务端失败    |
| UBS_ENGINE_ERR_AUTH_FAILED       | UBSE服务端鉴权不通过   |
| UBS_ENGINE_ERR_TIMEOUT           | UBSE服务端处理超时     |
| UBS_ENGINE_ERR_CONNECT_UBM_FAILED | 访问UBM接口失败 |
| UBS_ENGINE_ERR_URMA_QOS_NOT_EXISTED | ETS QoS模板未创建 |
| UBS_ENGINE_ERR_INTERNAL          | UBSE服务端内部错误     |

**约束 CONSTRAINTS**

暂无

**附注 NOTES**

调用方需释放configs内存

**样例 EXAMPLES**

以下程序初始化UBSE客户端，查询QoS配置信息。

```c
#include <stdio.h>
#include <stdlib.h>
#include <libubse.h>
#include <ubs_engine_urma.h>

int main(void)
{
    int32_t ret;
    uint32_t count = 0;
    ubs_urma_qos_config_t* configs = NULL;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed.\n");
        return -1;
    }

    ret = ubs_urma_qos_get(&configs, &count);
    if (UBS_SUCCESS != ret) {
        perror("get qos failed.\n");
        ubs_engine_client_finalize();
        return -1;
    }

    for (uint32_t i = 0; i < count; i++) {
        printf("QoS config %u: priority=%u, bandwidth=%u Gbps\n",
               i, configs[i].priority, configs[i].bandwidth);
    }

    free(configs);
    ubs_engine_client_finalize();

    return 0;
}
```

## libubse npu

### ubs\_npu\_device\_list\_query

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
int32_t ubs_npu_device_list_query(ubs_ub_devices_list_t* device_list);
```

**描述 DESCRIPTION**

查询系统中所有UB设备列表，包括NPU、BUS INSTANCE、NIC PFE、NIC VFE和UB CTRL等设备类型的拓扑属性信息。

**参数 PARAMETERS**

| name         | IN/OUT | description                                                        |
| ------------ | ------ | ------------------------------------------------------------------ |
| device\_list | OUT    | UB设备列表，调用方需预先申请内存，查询完成后需使用 `ubs_npu_device_list_free` 释放内部动态分配的子结构 |

- 数据结构说明

```c
#define MACRO_UBSE_UB_DEVICE_GUID_SIZE 32
#define MACRO_UBSE_UB_UPI_STR_SIZE 4

typedef enum {
    UBS_BUSI = 1,
    UBS_NPU = 2,
    UBS_NIC_PFE = 3,
    UBS_NIC_VFE = 4,
    UBS_UBCTRL = 5
} ubs_device_type;

typedef struct {
    ubs_device_type device_type;
    uint8_t slot_id;
    uint8_t chip_id;
    uint8_t die_id;
    uint16_t pf_id;
    uint16_t vf_id;
} ubs_ub_devices_type_t;

typedef struct {
    uint8_t slot_id;
    uint8_t chip_id;
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t bus_instance_guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t affinity_devices_count;
    ubs_ub_devices_type_t affinity_devices[];
} npu_attr_t;

typedef struct {
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t sub_devices_count;
    ubs_ub_devices_type_t sub_devices[];
} busi_attr_t;

typedef struct {
    uint8_t slot_id;
    uint8_t chip_id;
    uint16_t pf_id;
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t bus_instance_guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t affinity_devices_count;
    ubs_ub_devices_type_t affinity_devices[];
} nic_pfe_attr_t;

typedef struct {
    uint8_t slot_id;
    uint8_t chip_id;
    uint16_t pf_id;
    uint16_t vf_id;
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t bus_instance_guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t affinity_devices_count;
    ubs_ub_devices_type_t affinity_devices[];
} nic_vfe_attr_t;

typedef struct {
    uint8_t slot_id;
    uint8_t chip_id;
    uint8_t die_id;
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
} ubctrl_attr_t;

typedef struct {
    ubs_device_type type;
    npu_attr_t* attr;
} ubs_npu_t;

typedef struct {
    ubs_device_type type;
    busi_attr_t* attr;
} ubs_busi_t;

typedef struct {
    ubs_device_type type;
    nic_pfe_attr_t* attr;
} ubs_nic_pfe_t;

typedef struct {
    ubs_device_type type;
    nic_vfe_attr_t* attr;
} ubs_nic_vfe_t;

typedef struct {
    ubs_device_type type;
    ubctrl_attr_t* attr;
} ubs_ubctrl_t;

typedef struct {
    ubs_ubctrl_t* ubctrl_ptr;
    uint8_t ubctrl_cnt;
    ubs_nic_pfe_t* nic_pfe_ptr;
    uint8_t nic_pfe_cnt;
    ubs_nic_vfe_t* nic_vfe_ptr;
    uint8_t nic_vfe_cnt;
    ubs_npu_t* npu_ptr;
    uint8_t npu_cnt;
    ubs_busi_t* busi_ptr;
    uint8_t busi_cnt;
} ubs_ub_devices_list_t;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

调用方需预先申请 `ubs_ub_devices_list_t` 结构体内存，传入有效指针。

查询完成后需调用 `ubs_npu_device_list_free` 释放内部动态分配的子结构（如 `attr` 指针、`affinity_devices` 柔性数组等），但不能 `free` 调用方自身申请的 `device_list` 结构体本身。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，查询UB设备列表。

```c
#include <stdio.h>
#include <stdlib.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    ubs_ub_devices_list_t device_list = {0};

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_npu_device_list_query(&device_list);
    if (UBS_SUCCESS != ret) {
        perror("query device list failed");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("npu_cnt=%u, busi_cnt=%u\n", device_list.npu_cnt, device_list.busi_cnt);

    ubs_npu_device_list_free(&device_list);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_npu\_product\_type\_query

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
int32_t ubs_npu_product_type_query(ubs_product_type* product_type);
```

**描述 DESCRIPTION**

查询当前主机的产品类型。产品类型为部署期确定的硬件静态属性，在UBSE进程生命周期内不会变化，取值如下：

| 取值 | 含义            |
| ---- | --------------- |
| 0    | SERVER（服务器） |
| 1    | POD_16_1825     |
| 2    | POD_32_1825     |

**参数 PARAMETERS**

| name          | IN/OUT | description                  |
| ------------- | ------ | ---------------------------- |
| product\_type | OUT    | 产品类型(ubs_product_type)，调用方需预先申请内存 |

- 数据结构说明

```c
typedef enum {
    UBS_PRODUCT_TYPE_SERVER = 0,
    UBS_PRODUCT_TYPE_POD_16_1825 = 1,
    UBS_PRODUCT_TYPE_POD_32_1825 = 2
} ubs_product_type;
```

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ERR\_BUFFER\_TOO\_SMALL         | 响应缓冲过小      |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

调用方需预先申请 `ubs_product_type` 内存，传入有效指针。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，查询当前主机的产品类型。

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    ubs_product_type product_type = UBS_PRODUCT_TYPE_SERVER;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_npu_product_type_query(&product_type);
    if (UBS_SUCCESS != ret) {
        perror("query product type failed");
        ubs_engine_client_finalize();
        return -1;
    }

    if (product_type == UBS_PRODUCT_TYPE_SERVER) {
        printf("product_type=SERVER\n");
    } else if (product_type == UBS_PRODUCT_TYPE_POD_16_1825) {
        printf("product_type=POD_16_1825\n");
    } else if (product_type == UBS_PRODUCT_TYPE_POD_32_1825) {
        printf("product_type=POD_32_1825\n");
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_npu\_device\_alloc

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
int32_t ubs_npu_device_alloc(ubs_ub_alloc_devices_info_t* alloc_info, uint8_t* new_bus_instance_guid,
                             ubs_ub_devices_list_t* device_list);
```

**描述 DESCRIPTION**

根据指定的UPI和设备需求列表，分配UB设备资源，返回新创建的bus实例GUID以及更新后的设备列表。

**参数 PARAMETERS**

| name                      | IN/OUT | description                                                        |
| ------------------------- | ------ | ------------------------------------------------------------------ |
| alloc\_info               | IN     | 分配请求信息，包含UPI字符串、bus实例GUID和目标设备列表                      |
| new\_bus\_instance\_guid  | OUT    | 新创建的bus实例GUID，长度为 `MACRO_UBSE_UB_DEVICE_GUID_SIZE`，调用方需预先申请内存 |
| device\_list              | OUT    | 分配后的UB设备列表，调用方需预先申请内存，完成后需使用 `ubs_npu_device_list_free` 释放内部子结构 |

- 数据结构说明

```c
#define MACRO_UBSE_UB_UPI_STR_SIZE 4
#define MACRO_UBSE_UB_DEVICE_GUID_SIZE 32

typedef struct {
    uint8_t upi_str[MACRO_UBSE_UB_UPI_STR_SIZE];
    uint8_t bus_instance_guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE];
    uint8_t ub_dev_list_count;
    ubs_ub_devices_type_t* ub_dev_list;
} ubs_ub_alloc_devices_info_t;
```

字段说明：

| 字段                    | 描述                                                           |
| ---------------------- | ------------------------------------------------------------ |
| upi\_str               | UPI标识，取值范围 `[1, 0x7fff-1001]`                               |
| bus\_instance\_guid    | 已有的bus实例GUID；传入空GUID（全0）表示创建新bus实例                    |
| ub\_dev\_list\_count   | 目标设备列表中的设备数量                                                 |
| ub\_dev\_list          | 目标设备列表指针，指定需要分配的设备类型和位置信息                                   |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description            |
| ------------------------------------ | ---------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针                    |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过           |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误            |
| UBS\_ENGINE\_ERR\_OUT\_OF\_RANGE     | UPI取值超出有效范围            |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | bus实例GUID不存在           |
| UBS\_ENGINE\_ERR\_EXISTED            | bus实例已存在               |

**约束 CONSTRAINTS**

UPI取值范围 `[1, 0x7fff-1001]`，超出范围返回 `UBS_ENGINE_ERR_OUT_OF_RANGE`。

`bus_instance_guid` 传入全0时创建新bus实例，传入非全0时在已有bus实例上追加设备。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，分配UB设备资源。

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    ubs_ub_devices_type_t dev = {
        .device_type = UBS_NPU,
        .slot_id = 1,
        .chip_id = 0,
        .die_id = 0,
        .pf_id = 0,
        .vf_id = 0
    };
    ubs_ub_alloc_devices_info_t alloc_info = {0};
    uint8_t new_guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE] = {0};
    ubs_ub_devices_list_t device_list = {0};

    alloc_info.upi_str[0] = 1;
    alloc_info.ub_dev_list_count = 1;
    alloc_info.ub_dev_list = &dev;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_npu_device_alloc(&alloc_info, new_guid, &device_list);
    if (UBS_SUCCESS != ret) {
        perror("alloc device failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_npu_device_list_free(&device_list);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_npu\_device\_free

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
int32_t ubs_npu_device_free(ubs_ub_alloc_devices_info_t* alloc_info);
```

**描述 DESCRIPTION**

释放已分配的UB设备资源，根据指定的UPI和bus实例GUID回收对应的设备。

**参数 PARAMETERS**

| name         | IN/OUT | description                                           |
| ------------ | ------ | ----------------------------------------------------- |
| alloc\_info  | IN     | 释放请求信息，包含UPI字符串、bus实例GUID和需要释放的设备列表 |

- 数据结构说明

同 `ubs_npu_device_alloc` 中的 `ubs_ub_alloc_devices_info_t` 结构体。

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | bus实例不存在    |

**约束 CONSTRAINTS**

只能释放已分配的设备资源。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，释放已分配的UB设备。

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    ubs_ub_devices_type_t dev = {
        .device_type = UBS_NPU,
        .slot_id = 1,
        .chip_id = 0
    };
    ubs_ub_alloc_devices_info_t alloc_info = {0};

    alloc_info.upi_str[0] = 1;
    alloc_info.ub_dev_list_count = 1;
    alloc_info.ub_dev_list = &dev;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_npu_device_free(&alloc_info);
    if (UBS_SUCCESS != ret) {
        perror("free device failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_npu\_device\_list\_free

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
void ubs_npu_device_list_free(ubs_ub_devices_list_t* device_list);
```

**描述 DESCRIPTION**

释放 `ubs_npu_device_list_query` 或 `ubs_npu_device_alloc` 返回的设备列表中动态分配的内部子结构（如各设备类型的 `attr` 指针、柔性数组 `affinity_devices` 等），但不释放调用方自身申请的 `device_list` 结构体。

**参数 PARAMETERS**

| name         | IN/OUT | description                                  |
| ------------ | ------ | -------------------------------------------- |
| device\_list | IN     | 需要释放内部子结构的设备列表，由调用方申请内存 |

**返回值 RETURN VALUE**

无。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

该函数仅释放设备列表内部动态分配的子结构，不释放 `device_list` 本身。调用方需自行管理 `device_list` 结构体的生命周期。

重复调用可能导致未定义行为，应确保每个 `device_list` 只调用一次。

**附注 NOTES**

调用顺序：先 `ubs_npu_device_list_free` 释放内部子结构，再由调用方释放自身申请的 `device_list` 内存（如栈上分配则无需 `free`）。

**样例 EXAMPLES**

以下程序演示查询设备列表后释放内部子结构。

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    ubs_ub_devices_list_t device_list = {0};

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_npu_device_list_query(&device_list);
    if (UBS_SUCCESS != ret) {
        perror("query device list failed");
        ubs_engine_client_finalize();
        return -1;
    }

    ubs_npu_device_list_free(&device_list);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_uba\_tid\_size\_query

**库 LIBRARY**

ubse库 (/usr/lib64/libubse-client.so)

**摘要 SYNOPSIS**

```c
#include <ubs_engine_npu.h>
int32_t ubs_uba_tid_size_query(uint8_t* bus_instance_guid, uint32_t* tid, uint64_t* uba, uint64_t* size);
```

**描述 DESCRIPTION**

根据bus实例GUID查询对应的UBA地址、TID标识和可用size信息。

**参数 PARAMETERS**

| name                     | IN/OUT | description                                            |
| ------------------------ | ------ | ------------------------------------------------------ |
| bus\_instance\_guid      | IN     | bus实例GUID，长度为 `MACRO_UBSE_UB_DEVICE_GUID_SIZE` |
| tid                      | OUT    | TID标识                                                |
| uba                      | OUT    | UBA地址                                                |
| size                     | OUT    | 可用size大小，单位Byte                                   |

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针          |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | bus实例不存在    |

**约束 CONSTRAINTS**

传入的 `bus_instance_guid` 必须是有效的已分配bus实例GUID。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

以下程序初始化UBSE客户端，查询指定bus实例的UBA TID size信息。

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_npu.h>

int main(void)
{
    int32_t ret;
    uint8_t guid[MACRO_UBSE_UB_DEVICE_GUID_SIZE] = {0};
    uint32_t tid = 0;
    uint64_t uba = 0;
    uint64_t size = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_uba_tid_size_query(guid, &tid, &uba, &size);
    if (UBS_SUCCESS != ret) {
        perror("query uba tid size failed");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("tid=%u, uba=%lu, size=%lu\n", tid, uba, size);

    ubs_engine_client_finalize();
    return 0;
}
```

## libubse-ssu-client

**概述**

UBSE SSU (Storage Service Unit) 存储服务单元提供了一组用于管理软件定义存储资源的接口，包括存储空间的分配与释放、已分配存储空间的查询、存储空间的挂载与卸载（普通模式 / 线性聚合 / 条带化聚合）、Host 访问权限的授予与撤销、命名空间统计信息查询以及 FE (Function Element) / VFE (Virtual Function Element) 设备的管理等能力。

所有接口均为阻塞式调用，通过与 UBSE 服务端通信完成资源操作。调用方需关注返回值以判断操作结果。

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**头文件**

`#include <ubs_engine_ssu.h>`

**宏定义**

| 宏名 | 值 | 说明 |
| ---- | -- | ---- |
| `UBS_SSU_MAX_NAME_LENGTH` | 48 | 请求标识最大长度，含结尾字符 `'\0'` |
| `UBS_SSU_MAX_TENANT_LENGTH` | 17 | 请求方 UPI (租户隔离标识) 最大长度，含结尾字符 `'\0'` |
| `UBS_SSU_MAX_NQN_LENGTH` | 69 | NVMe NQN 最大长度，含结尾字符 `'\0'` |
| `UBS_SSU_MAX_EID_LENGTH` | 40 | EID 最大长度（URMA EID 同款冒号格式：8 段 4 位 hex 冒号分隔，39 字符），含结尾字符 `'\0'` |
| `UBS_SSU_MAX_UUID_LENGTH` | 37 | UUID 标准长度，含结尾字符 `'\0'` |
| `UBS_SSU_MAX_DEV_PATH_LENGTH` | 63 | 设备路径最大长度，含结尾字符 `'\0'` |
| `UBS_SSU_MAX_DEV_NAME_LENGTH` | 33 | 聚合块设备名称最大长度，含结尾字符 `'\0'` |
| `UBS_SSU_RAID5_MIN_MEMBER_NUM` | 3 | RAID5 最少成员设备数 |
| `UBS_SSU_GUID_LENGTH` | 32 | GUID 字节数组大小，定长，非字符串 |

**枚举类型**

```c
// LBA 格式，值为对应字节数
typedef enum {
    UBS_SSU_LBA_FORMAT_512 = 512, // 512B
    UBS_SSU_LBA_FORMAT_4K = 4096, // 4K
} ubs_ssu_lba_format_t;

// 聚合 RAID 级别
typedef enum {
    UBS_SSU_RAID0 = 0, // RAID0 条带化
    UBS_SSU_RAID5 = 5, // RAID5 条带化带校验
} ubs_ssu_raid_level_t;

// 条带化 chunk 大小，值为对应 KB 数，需满足 ubs_ssu_lba_format_t 的整数倍；RAID5 还须为系统页大小的整数倍且为 2 的幂
typedef enum {
    UBS_SSU_CHUNK_SIZE_4K = 4,
    UBS_SSU_CHUNK_SIZE_16K = 16,
    UBS_SSU_CHUNK_SIZE_32K = 32,
    UBS_SSU_CHUNK_SIZE_64K = 64,
    UBS_SSU_CHUNK_SIZE_128K = 128,
    UBS_SSU_CHUNK_SIZE_256K = 256,
    UBS_SSU_CHUNK_SIZE_512K = 512,
} ubs_ssu_chunk_size_t;

// 分配策略
typedef enum {
    UBS_SSU_ALLOC_STRATEGY_STRIPED = 0, // 分布式策略，尽量从多个设备均等分配，适用于条带化编址使用场景
    UBS_SSU_ALLOC_STRATEGY_LINEAR = 1,  // 顺序策略，尽量从单个设备分配，适用于线性编址使用场景
} ubs_ssu_alloc_strategy_t;
```

**结构体类型**

```c
// 分配存储空间请求参数
typedef struct {
    char name[UBS_SSU_MAX_NAME_LENGTH];     // 请求标识，最大48个字符
    uint64_t ns_size;                       // 申请总容量，单位字节；条带化策略时需整除 ns_num，
                                            // 且整除后需为 chunk_size 的整数倍
    uint32_t ns_num;                        // 命名空间数量，等于1时 strategy 不生效
    ubs_ssu_lba_format_t lba_format;        // LBA 格式
    ubs_ssu_alloc_strategy_t strategy;      // 分配策略
    char tenant[UBS_SSU_MAX_TENANT_LENGTH]; // 请求方租户隔离标识
} ubs_ssu_alloc_space_req_t;

// 命名空间信息
typedef struct {
    char tgt_eid[UBS_SSU_MAX_EID_LENGTH];          // Target EID
    char tgt_nqn[UBS_SSU_MAX_NQN_LENGTH];          // 子系统 NQN
    char ns_uuid[UBS_SSU_MAX_UUID_LENGTH];         // 物理设备 UUID
    uint32_t ns_id;                                // 命名空间 ID
    char ns_dev_path[UBS_SSU_MAX_DEV_PATH_LENGTH]; // 命名空间设备路径
    uint64_t ns_size;                              // 分配的容量，单位字节
    ubs_ssu_lba_format_t lba_format;               // LBA 格式
    uint32_t nqn_count;                            // hostNqn 数量
    char** host_nqns;                              // hostNqn 列表
} ubs_ssu_namespace_info_t;

// 分配存储空间结果
typedef struct {
    char name[UBS_SSU_MAX_NAME_LENGTH];     // 请求标识，最大48个字符
    char resource_uuid[UBS_SSU_MAX_UUID_LENGTH]; // 分配唯一标识，每次分配生成一次，供精确释放等场景使用
    ubs_ssu_alloc_strategy_t strategy;      // 分配策略
    uint32_t namespace_cnt;                 // 命名空间信息数量
    ubs_ssu_namespace_info_t *namespaces;    // 命名空间信息列表，由 SDK 内部动态分配，需通过释放接口回收
} ubs_ssu_alloc_result_t;

// 挂载|卸载存储空间请求参数
typedef struct {
    char name[UBS_SSU_MAX_NAME_LENGTH];   // 需挂载|卸载的存储空间标识，最大48个字符
    char nqn[UBS_SSU_MAX_NQN_LENGTH];     // Host 的 NVMe Qualified Name
    char src_eid[UBS_SSU_MAX_EID_LENGTH]; // 源 EID，可选：留空由服务端自动获取；非空时为39字符冒号格式EID（虚机场景填虚机EID）
} ubs_ssu_space_req_t;

// 挂载|卸载线性编址存储空间请求参数
typedef struct {
    char name[UBS_SSU_MAX_NAME_LENGTH];         // 需挂载|卸载的存储空间标识
    char nqn[UBS_SSU_MAX_NQN_LENGTH];           // Host 的 NVMe Qualified Name
    char src_eid[UBS_SSU_MAX_EID_LENGTH];       // 源 EID，可选：留空由服务端自动获取；非空时为39字符冒号格式EID（虚机场景填虚机EID）
    char dev_name[UBS_SSU_MAX_DEV_NAME_LENGTH]; // 聚合后的块设备名称，由外部指定
} ubs_ssu_linear_space_req_t;

// 挂载|卸载条带化编址存储空间请求参数
typedef struct {
    char name[UBS_SSU_MAX_NAME_LENGTH];         // 需挂载|卸载的存储空间标识
    char nqn[UBS_SSU_MAX_NQN_LENGTH];           // Host 的 NVMe Qualified Name
    char src_eid[UBS_SSU_MAX_EID_LENGTH];       // 源 EID，可选：留空由服务端自动获取；非空时为39字符冒号格式EID（虚机场景填虚机EID）
    char dev_name[UBS_SSU_MAX_DEV_NAME_LENGTH]; // 聚合后的块设备名称，由外部指定
    ubs_ssu_raid_level_t level;                 // RAID 级别 (UBS_SSU_RAID0 或 UBS_SSU_RAID5)
    ubs_ssu_chunk_size_t chunk_size;            // 条带化的 chunk 大小
} ubs_ssu_striped_space_req_t;

// 虚拟功能单元 (VFE) 信息
typedef struct {
    uint8_t slot_id;  // 槽位 ID
    uint8_t chip_id;  // 芯片 ID
    uint8_t die_id;   // Die ID
    uint16_t pfe_id;  // 物理功能单元 ID
    uint16_t vfe_id;  // 虚拟功能单元 ID
    uint8_t vfe_guid[UBS_SSU_GUID_LENGTH];               // vfe GUID
    uint8_t bind_bus_instance_guid[UBS_SSU_GUID_LENGTH]; // 绑定的总线实例 GUID
} ubs_ub_vfe_t;

// 功能单元 (FE) 信息，包含所属 PFE 及其下的 VFE 列表
typedef struct {
    uint8_t slot_id;        // 槽位 ID
    uint8_t chip_id;        // 芯片 ID
    uint8_t die_id;         // Die ID
    uint16_t pfe_id;        // 物理功能单元 ID
    uint8_t pfe_guid[UBS_SSU_GUID_LENGTH]; // pfe GUID
    uint32_t vfe_cnt;       // VFE 数量
    ubs_ub_vfe_t *vfe_list; // VFE 列表，由 SDK 内部动态分配，需通过释放接口回收
} ubs_ub_fe_t;

// 存储空间连接信息
typedef struct {
    char src_eid[UBS_SSU_MAX_EID_LENGTH];  // Source EID
    char tgt_eid[UBS_SSU_MAX_EID_LENGTH];  // Target EID
    char tgt_nqn[UBS_SSU_MAX_NQN_LENGTH];  // Target NQN
    char host_nqn[UBS_SSU_MAX_NQN_LENGTH]; // 默认 NQN
    char ns_uuid[UBS_SSU_MAX_UUID_LENGTH]; // 物理设备 UUID
    uint32_t ns_id;                        // 命名空间 ID
} ubs_ssu_connect_info_t;

// 存储空间状态
typedef struct {
    char ns_uuid[UBS_SSU_MAX_UUID_LENGTH]; // 物理设备 UUID
    uint32_t ns_id;                        // 命名空间 ID
    uint64_t total_size;                   // 总容量，单位字节
    uint64_t used_size;                    // 已用容量，单位字节
} ubs_ssu_ns_stats_t;
```

### ubs\_ssu\_alloc\_info\_list

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_alloc_info_list(ubs_ssu_alloc_result_t **results, uint32_t *result_cnt);
```

**描述 DESCRIPTION**

获取系统中所有已分配的 SSU 存储空间详细信息，包括命名空间列表、容量、LBA 格式和使用类型等。

**参数 PARAMETERS**

| name         | IN/OUT | description                                                                                          |
| ------------ | ------ | ---------------------------------------------------------------------------------------------------- |
| results      | OUT    | 已分配空间信息列表，调用成功时由 SDK 内部动态分配，调用方需通过 `ubs_ssu_alloc_info_list_free` 释放内存 |
| result\_cnt  | OUT    | 已分配空间信息数量                                                                                    |

**参数校验限制 VALIDATION**

- `results`：不能为 NULL
- `result_cnt`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

调用方需传入有效的二级指针用于接收结果列表。返回成功后，调用方需调用 `ubs_ssu_alloc_info_list_free` 释放 `results` 及其内部动态分配的子结构。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <ubs_engine.h>
#include <ubs_engine_ssu.h>

int main(void)
{
    int32_t ret;
    ubs_ssu_alloc_result_t *results = NULL;
    uint32_t cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    ret = ubs_ssu_alloc_info_list(&results, &cnt);
    if (UBS_SUCCESS != ret) {
        perror("alloc info list failed");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("alloc result count: %u\n", cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        printf("  name=%s, ns_cnt=%u\n", results[i].name, results[i].namespace_cnt);
    }

    ubs_ssu_alloc_info_list_free(&results, cnt);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_ssu\_alloc\_info\_list\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_alloc_info_list_free(ubs_ssu_alloc_result_t **results, uint32_t result_cnt);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_alloc_info_list` 返回的存储空间信息列表，包括列表本身及其内部动态分配的 `namespaces` 数组和 `host_nqns` 数组。

**参数 PARAMETERS**

| name         | IN/OUT | description                                                          |
| ------------ | ------ | -------------------------------------------------------------------- |
| results      | IN     | `ubs_ssu_alloc_info_list` 返回的列表指针                              |
| result\_cnt  | IN     | 列表元素数量，与 `ubs_ssu_alloc_info_list` 输出的 `result_cnt` 一致   |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`result_cnt` 必须与 `ubs_ssu_alloc_info_list` 输出的值一致，否则可能造成内存泄漏或越界访问。`results` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_ns\_dev\_paths\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_ns_dev_paths_free(char ***ns_dev_paths, uint32_t ns_dev_path_cnt);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_space_attach` / `ubs_ssu_linear_space_attach` / `ubs_ssu_striped_space_attach` 返回的命名空间设备路径列表。

**参数 PARAMETERS**

| name              | IN/OUT | description                                                                |
| ----------------- | ------ | -------------------------------------------------------------------------- |
| ns\_dev\_paths    | IN     | 设备路径列表指针                                                            |
| ns\_dev\_path\_cnt | IN     | 设备路径数量，与挂载接口输出的 `ns_dev_path_cnt` 一致                        |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`ns_dev_path_cnt` 必须与挂载接口输出的值一致。`ns_dev_paths` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_ns\_stats\_get

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_ns_stats_get(const char *name, ubs_ssu_ns_stats_t **ns_stats_list, uint32_t *ns_stats_cnt);
```

**描述 DESCRIPTION**

查询指定存储空间下各命名空间的容量使用情况，包括总容量和已用容量。

**参数 PARAMETERS**

| name            | IN/OUT | description                                                                                          |
| --------------- | ------ | ---------------------------------------------------------------------------------------------------- |
| name            | IN     | 存储空间标识                                                                                          |
| ns\_stats\_list | OUT    | 命名空间统计信息列表，调用成功时由 SDK 内部动态分配，调用方需通过 `ubs_ssu_ns_stats_free` 释放内存     |
| ns\_stats\_cnt  | OUT    | 命名空间统计信息数量                                                                                  |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47（< UBS_SSU_MAX_NAME_LENGTH=48）；仅允许字符 [a-zA-Z0-9_-.:]
- `ns_stats_list`：不能为 NULL
- `ns_stats_cnt`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 存储空间不存在 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

`name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。返回成功后需调用 `ubs_ssu_ns_stats_free` 释放。

**附注 NOTES**

暂无。

### ubs\_ssu\_ns\_stats\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_ns_stats_free(ubs_ssu_ns_stats_t **ns_stats_list);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_ns_stats_get` 返回的命名空间统计信息列表。

**参数 PARAMETERS**

| name            | IN/OUT | description                                        |
| --------------- | ------ | -------------------------------------------------- |
| ns\_stats\_list | IN     | `ubs_ssu_ns_stats_get` 返回的列表指针               |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`ns_stats_list` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_connect\_info\_get

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_connect_info_get(const char *name, ubs_ub_vfe_t *vfe,
                                 ubs_ssu_connect_info_t **connect_info_list,
                                 uint32_t *connect_info_cnt);
```

**描述 DESCRIPTION**

查询指定存储空间在指定 VFE 上的 NVMe 连接信息，包括子系统 NQN、Host NQN、命名空间 ID 等。

**参数 PARAMETERS**

| name               | IN/OUT | description                                                                                                    |
| ------------------- | ------ | -------------------------------------------------------------------------------------------------------------- |
| name                | IN     | 存储空间标识                                                                                                    |
| vfe                 | IN     | VFE 信息，可选参数；指定 vfe 时连接信息里的 `src_eid` 为指定 vfe 的 eid，否则 `src_eid` 为 host 侧分配给 ssu 的 fe 的 eid |
| connect\_info\_list | OUT    | 连接信息列表，调用成功时由 SDK 内部动态分配，调用方需通过 `ubs_ssu_connect_info_free` 释放内存                   |
| connect\_info\_cnt  | OUT    | 连接信息数量                                                                                                    |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47（< UBS_SSU_MAX_NAME_LENGTH=48）；仅允许字符 [a-zA-Z0-9_-.:]
- `vfe`：可为 NULL；非 NULL 时作为查询过滤条件
- `connect_info_list`：不能为 NULL
- `connect_info_cnt`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 存储空间或 VFE 不存在 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

`name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。返回成功后需调用 `ubs_ssu_connect_info_free` 释放。

**附注 NOTES**

`vfe` 参数可为 NULL，表示不限定 VFE。

### ubs\_ssu\_connect\_info\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_connect_info_free(ubs_ssu_connect_info_t **connect_info_list);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_connect_info_get` 返回的连接信息列表。

**参数 PARAMETERS**

| name               | IN/OUT | description                                       |
| ------------------- | ------ | ------------------------------------------------- |
| connect\_info\_list | IN     | `ubs_ssu_connect_info_get` 返回的列表指针          |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`connect_info_list` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_space\_alloc

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_alloc(const ubs_ssu_alloc_space_req_t *req, ubs_ssu_alloc_result_t **result);
```

**描述 DESCRIPTION**

根据请求参数分配指定数量和大小的命名空间，支持顺序分配 (`UBS_SSU_ALLOC_STRATEGY_LINEAR`) 和分布式分配 (`UBS_SSU_ALLOC_STRATEGY_STRIPED`) 两种策略。

**参数 PARAMETERS**

| name   | IN/OUT | description                                                                                                |
| ------ | ------ | ---------------------------------------------------------------------------------------------------------- |
| req    | IN     | 分配请求参数                                                                                                |
| result | OUT    | 分配结果指针的地址，由 SDK 内部动态分配整个 `ubs_ssu_alloc_result_t` 对象；调用方需通过 `ubs_ssu_alloc_info_free` 释放 |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->ns_num`：必须 >= 1；等于 1 时 `strategy` 不能为 STRIPED
- `req->ns_size`：必须 > 0 且为 1GiB（1024^3 字节）的整数倍；`strategy` 为 STRIPED 时需能整除 `ns_num`
- `req->lba_format`：仅允许 UBS_SSU_LBA_FORMAT_512 或 UBS_SSU_LBA_FORMAT_4K
- `req->strategy`：仅允许 STRIPED / LINEAR / NORMAL
- `req->tenant`：允许为空；非空时长度 < UBS_SSU_MAX_TENANT_LENGTH(17)，仅允许 [a-zA-Z0-9_-.:]
- `result`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                          |
| -------------------------------------- | ------------------------------------ |
| UBS\_ERR\_NULL\_POINTER                | 空指针                                |
| UBS\_ERR\_OUT\_OF\_RANGE               | 参数超出范围 (ns_size 不满足整除条件或 name 超长等) |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败                    |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过                  |
| UBS\_ENGINE\_ERR\_EXISTED              | 存储空间已存在                        |
| UBS\_ENGINE\_ERR\_ALREADY\_ALLOCATED   | 存储空间已分配，重复分配报错           |
| UBS\_ENGINE\_ERR\_SSU\_INSUFFICIENT\_SPACE | 设备可用空间不足（含租户设备配额用尽，见 `tenant.perTenantMaxDevicePercent` 配置） |
| UBS\_ENGINE\_ERR\_ALLOCATE             | 算法分配失败                          |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时                    |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误                    |

**约束 CONSTRAINTS**

- 当 `ns_num` 为 1 时，`strategy` 参数不生效。
- 空间已分配时重复分配将报错，不再幂等返回成功。
- 条带化策略时 `ns_size` 需整除 `ns_num`，且整除后需为 `chunk_size` 的整数倍。
- 返回成功后需调用 `ubs_ssu_alloc_info_free` 释放 `result`。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_ssu.h>

int main(void)
{
    int32_t ret;
    ubs_ssu_alloc_space_req_t req = {0};
    ubs_ssu_alloc_result_t *result = NULL;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    snprintf(req.name, sizeof(req.name), "space-001");
    req.ns_size = 1ULL * 1024 * 1024 * 1024; /* 1 GiB */
    req.ns_num = 2;
    req.lba_format = UBS_SSU_LBA_FORMAT_4K;
    req.strategy = UBS_SSU_ALLOC_STRATEGY_STRIPED;

    ret = ubs_ssu_space_alloc(&req, &result);
    if (UBS_SUCCESS != ret) {
        perror("space alloc failed");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("alloc success, name=%s, ns_cnt=%u\n", result->name, result->namespace_cnt);
    ubs_ssu_alloc_info_free(&result);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_ssu\_alloc\_info\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_alloc_info_free(ubs_ssu_alloc_result_t **result);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_space_alloc` 返回的分配结果，释放 `result` 指向的整个 `ubs_ssu_alloc_result_t` 对象（包括其内部动态分配的 `namespaces` 数组和 `host_nqns` 数组），并将调用方的指针置为 NULL。

**参数 PARAMETERS**

| name   | IN/OUT | description                                          |
| ------ | ------ | ---------------------------------------------------- |
| result | IN/OUT | 指向 `ubs_ssu_alloc_result_t*` 的指针，可为 NULL   |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`result` 为 NULL 或 `*result` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_space\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_free(const char *name);
```

**描述 DESCRIPTION**

释放之前通过 `ubs_ssu_space_alloc` 分配的存储空间及其关联的所有命名空间。

**参数 PARAMETERS**

| name | IN/OUT | description                          |
| ---- | ------ | ------------------------------------ |
| name | IN     | 要释放的存储空间标识，与分配时的 name 参数一致 |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47（< UBS_SSU_MAX_NAME_LENGTH=48）；仅允许字符 [a-zA-Z0-9_-.:]

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description                  |
| ------------------------------------ | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 参数超出范围             |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NO\_NEED\_FREE     | 存储空间不存在或已释放，无需释放报错 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- `name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。
- 释放操作不再幂等，释放不存在的空间将报错 (`UBS_ENGINE_ERR_NO_NEED_FREE`)。

**附注 NOTES**

暂无。

### ubs\_ssu\_space\_free\_by\_resource\_uuid

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_free_by_resource_uuid(const char *name, const char *resource_uuid);
```

**描述 DESCRIPTION**

按 resourceUuid 精确释放已分配的存储空间。仅释放 name 下指定 resource_uuid 对应的那一次分配，适用于同名多次分配（如脑裂合并遗留）场景。resource_uuid 可先通过 `ubs_ssu_alloc_info_list` 查询获得。

**参数 PARAMETERS**

| name | IN/OUT | description                          |
| ---- | ------ | ------------------------------------ |
| name | IN     | 要释放的存储空间标识，与分配时的 name 参数一致 |
| resource_uuid | IN     | 分配唯一标识，由 `ubs_ssu_space_alloc` 返回的 resource_uuid |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47（< UBS_SSU_MAX_NAME_LENGTH=48）；仅允许字符 [a-zA-Z0-9_-.:]
- `resource_uuid`：不能为 NULL；长度 1~36（< UBS_SSU_MAX_UUID_LENGTH=37）；仅允许字符 [0-9a-f-]（与服务端 GenerateUuid 输出格式对齐）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description                  |
| ------------------------------------ | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 或 resource_uuid 参数超出范围 |
| UBS\_ERR\_INVALID\_ARG               | resource_uuid 包含非法字符，仅允许 [0-9a-f-] |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_MASTER\_NOT\_READY | master账本未就绪（首次采集/重建未完成），可重试 |
| UBS\_ENGINE\_ERR\_NO\_NEED\_FREE     | 存储空间不存在或已释放（含 resource_uuid 未命中），无需释放报错 |
| UBS\_ENGINE\_ERR\_SSU\_NEED\_DETACH\_BEFORE\_FREE | 该次分配的空间已挂载，需先卸载再释放 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- `name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。
- `resource_uuid` 长度不能超过 `UBS_SSU_MAX_UUID_LENGTH - 1` 个字符。
- 释放操作不再幂等，释放不存在的空间将报错 (`UBS_ENGINE_ERR_NO_NEED_FREE`)。

**附注 NOTES**

- 与 `ubs_ssu_space_free` 的语义差异：`ubs_ssu_space_free(name)` 释放该 name 下全部分配（含同名多份）；本接口仅精确释放指定 resource_uuid 对应的那一次分配。
- 同名存在多条分配（疑似脑裂残留）时，attach/detach 等 name 维度操作会因歧义被拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`），需先通过 `ubs_ssu_alloc_info_list` 查询各次分配的 resource_uuid，对已挂载的那份先用 `ubs_ssu_space_detach_by_resource_uuid`（Linear/Striped 空间用对应 `ubs_ssu_linear_space_detach_by_resource_uuid`、`ubs_ssu_striped_space_detach_by_resource_uuid`）精确卸载解锁，再用本接口逐份释放消歧。
- Go SDK 对应接口为 `UbsSsuFreeSpaceByResourceUuid(name, resourceUuid string)`；Python SDK 未提供独立接口，`ubs_ssu_space_free(name, resource_uuid=None)` 的 `resource_uuid` 为可选参数，指定时等价于本接口。

### ubs\_ssu\_access\_permission\_add

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_access_permission_add(const char *name, const char *nqn);
```

**描述 DESCRIPTION**

为指定的 Host 授予对已分配存储空间的访问权限，在 Target 侧将 Host NQN 添加到子系统的允许主机列表中，使该 Host 可以通过 NVMe-oF 协议访问对应命名空间。

**参数 PARAMETERS**

| name | IN/OUT | description                          |
| ---- | ------ | ------------------------------------ |
| name | IN     | 存储空间标识，与分配时的 name 参数一致 |
| nqn  | IN     | Host 的 NVMe Qualified Name，标识被授权的主机 |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `nqn`：不能为 NULL；长度 1~68（< UBS_SSU_MAX_NQN_LENGTH=69）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 或 nqn 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 存储空间不存在 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

- `name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。
- `nqn` 长度不能超过 `UBS_SSU_MAX_NQN_LENGTH - 1` 个字符。

**附注 NOTES**

重复添加同一 Host 的访问权限是否成功取决于底层适配器实现（适配器不幂等时重复添加可能报错），调用方不应依赖幂等性保证进行重试。

### ubs\_ssu\_access\_permission\_remove

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_access_permission_remove(const char *name, const char *nqn);
```

**描述 DESCRIPTION**

撤销指定 Host 对已分配存储空间的访问权限，在 Target 侧将 Host NQN 从子系统的允许主机列表中移除，使该 Host 无法再通过 NVMe-oF 协议访问对应命名空间。

**参数 PARAMETERS**

| name | IN/OUT | description                          |
| ---- | ------ | ------------------------------------ |
| name | IN     | 存储空间标识，与分配时的 name 参数一致 |
| nqn  | IN     | Host 的 NVMe Qualified Name，标识被撤销权限的主机 |

**参数校验限制 VALIDATION**

- `name`：不能为 NULL；长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `nqn`：不能为 NULL；长度 1~68（< UBS_SSU_MAX_NQN_LENGTH=69）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ERR\_OUT\_OF\_RANGE             | name 或 nqn 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | 存储空间不存在 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

- `name` 长度不能超过 `UBS_SSU_MAX_NAME_LENGTH - 1` 个字符。
- `nqn` 长度不能超过 `UBS_SSU_MAX_NQN_LENGTH - 1` 个字符。

**附注 NOTES**

- 命名空间已被删除（不在设备缓存中）时，移除操作幂等跳过；重复移除访问权限是否成功取决于底层适配器实现。
- 移除权限前应确保该 Host 已断开与对应命名空间的连接。

### ubs\_ssu\_space\_attach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_attach(const ubs_ssu_space_req_t *req, char ***ns_dev_paths,
                             uint32_t *ns_dev_path_cnt);
```

**描述 DESCRIPTION**

将指定的存储空间挂载到系统，使其可被主机访问。

对应 NORMAL 分配策略，支持多节点共享挂载：多个节点可同时挂载同一空间的裸命名空间设备，其他节点已挂载不影响本节点挂载；仅本节点重复挂载报 `UBS_ENGINE_ERR_ALREADY_ATTACHED`。

**参数 PARAMETERS**

| name              | IN/OUT | description                                                                                              |
| ----------------- | ------ | -------------------------------------------------------------------------------------------------------- |
| req               | IN     | 挂载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name 和源 EID                                      |
| ns\_dev\_paths    | OUT    | 命名空间设备路径列表，由 SDK 内部动态分配，调用方需通过 `ubs_ssu_ns_dev_paths_free` 释放                  |
| ns\_dev\_path\_cnt | OUT    | 命名空间设备路径数量                                                                                      |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `ns_dev_paths`：不能为 NULL
- `ns_dev_path_cnt`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 参数超出范围             |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_ALREADY\_ATTACHED    | 本节点已挂载，重复挂载报错     |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

返回成功后需调用 `ubs_ssu_ns_dev_paths_free` 释放 `ns_dev_paths`。

**附注 NOTES**

暂无。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_ssu.h>

int main(void)
{
    int32_t ret;
    ubs_ssu_space_req_t req = {0};
    char **dev_paths = NULL;
    uint32_t dev_path_cnt = 0;

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    snprintf(req.name, sizeof(req.name), "space-001");
    snprintf(req.nqn, sizeof(req.nqn), "nqn.2024-01.com.huawei:host1");
    snprintf(req.src_eid, sizeof(req.src_eid), "be10:0123:4567:003f:89ab:cdef:0123:4567");

    ret = ubs_ssu_space_attach(&req, &dev_paths, &dev_path_cnt);
    if (UBS_SUCCESS != ret) {
        perror("space attach failed");
        ubs_engine_client_finalize();
        return -1;
    }

    for (uint32_t i = 0; i < dev_path_cnt; i++) {
        printf("dev_path[%u] = %s\n", i, dev_paths[i]);
    }
    ubs_ssu_ns_dev_paths_free(&dev_paths, dev_path_cnt);
    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_ssu\_space\_detach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_detach(const ubs_ssu_space_req_t *req);
```

**描述 DESCRIPTION**

将指定的存储空间从系统卸载，释放设备占用。

对应 NORMAL 分配策略：多节点共享挂载，本节点卸载不影响其他节点的挂载，仅当最后一个节点卸载后空间才回退为未挂载状态。

**参数 PARAMETERS**

| name | IN/OUT | description                                                |
| ---- | ------ | ---------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name 和源 EID |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 参数超出范围             |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

卸载前需确保没有进程正在使用该存储空间。

**附注 NOTES**

同名存在多条分配（疑似脑裂残留）导致按 name 卸载被歧义拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）时，可改用 `ubs_ssu_space_detach_by_resource_uuid` 精确卸载其中一份。

### ubs\_ssu\_space\_detach\_by\_resource\_uuid

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_space_detach_by_resource_uuid(const ubs_ssu_space_req_t *req, const char *resource_uuid);
```

**描述 DESCRIPTION**

按 resourceUuid 精确卸载已挂载的存储空间。按 (name, resource_uuid) 复合键精确定位账本条目卸载，跳过同名多 resourceUuid 的歧义拒绝，适用于同名多次分配（如脑裂合并遗留）场景。resource_uuid 可先通过 `ubs_ssu_alloc_info_list` 查询获得；未命中报 `UBS_ENGINE_ERR_SSU_SPACE_NOT_FOUND`。

对应 NORMAL 分配策略：多节点共享挂载，本节点卸载不影响其他节点的挂载，仅当最后一个节点卸载后空间才回退为未挂载状态。

**参数 PARAMETERS**

| name | IN/OUT | description                                                |
| ---- | ------ | ---------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name 和源 EID |
| resource\_uuid | IN     | 分配唯一标识，由 `ubs_ssu_space_alloc` 返回的 resource_uuid |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `resource_uuid`：不能为 NULL；长度 1~36（< UBS_SSU_MAX_UUID_LENGTH=37）；仅允许字符 [0-9a-f-]（与服务端 GenerateUuid 输出格式对齐）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 或 resource\_uuid 参数超出范围 |
| UBS\_ERR\_INVALID\_ARG                 | resource\_uuid 包含非法字符，仅允许 [0-9a-f-] |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_SSU\_SPACE\_NOT\_FOUND | name 下不存在该 resourceUuid |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- 卸载前需确保没有进程正在使用该存储空间。
- `resource_uuid` 长度不能超过 `UBS_SSU_MAX_UUID_LENGTH - 1` 个字符。

**附注 NOTES**

- 与 `ubs_ssu_space_detach` 的语义差异：`ubs_ssu_space_detach(req)` 按 name 解析，同名多 resourceUuid（脑裂合并遗留）时被拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）；本接口按 (name, resource_uuid) 复合键精确定位，跳过歧义拒绝。
- 精确卸载解锁后即可调用 `ubs_ssu_space_free_by_resource_uuid(name, resource_uuid)` 逐份释放清理。
- Go SDK 通过 `UbsSsuSpaceReq.ResourceUUID` 可选字段、Python SDK 通过 `UbsSsuSpaceReq.resource_uuid` 可选字段、CLI 通过 `ubsectl-ssu detach -u` 提供同等能力（空值按 name 解析）。

### ubs\_ssu\_linear\_space\_attach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_linear_space_attach(const ubs_ssu_linear_space_req_t *req,
                                    char ***ns_dev_paths, uint32_t *ns_dev_path_cnt,
                                    char dev_path[UBS_SSU_MAX_DEV_PATH_LENGTH]);
```

**描述 DESCRIPTION**

将多个命名空间设备以线性拼接方式聚合为一个逻辑块设备并挂载。

对应 LINEAR 分配策略，独占挂载：同一时间仅允许一个节点挂载。仅 attacher 节点重复挂载返回 `UBS_ENGINE_ERR_ALREADY_ATTACHED`；空间被其他节点挂载时返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name              | IN/OUT | description                                                                                              |
| ----------------- | ------ | -------------------------------------------------------------------------------------------------------- |
| req               | IN     | 挂载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID 和聚合后的块设备名称                  |
| ns\_dev\_paths    | OUT    | 命名空间设备路径列表，由 SDK 内部动态分配，调用方需通过 `ubs_ssu_ns_dev_paths_free` 释放                  |
| ns\_dev\_path\_cnt | OUT    | 命名空间设备路径数量                                                                                      |
| dev\_path         | OUT    | 挂载后的聚合设备路径，调用方需分配不小于 `UBS_SSU_MAX_DEV_PATH_LENGTH` 字节的缓冲区                       |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32（< UBS_SSU_MAX_DEV_NAME_LENGTH=33）；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `ns_dev_paths`：不能为 NULL
- `ns_dev_path_cnt`：不能为 NULL
- `dev_path`：调用方需分配不小于 UBS_SSU_MAX_DEV_PATH_LENGTH(63) 字节的缓冲区

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 或 dev\_name 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_ALREADY\_ATTACHED    | 本节点已挂载，重复挂载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间已被其他节点挂载，独占策略下无权挂载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- 线性编址模式下，数据按顺序填充各成员设备。
- 返回成功后需调用 `ubs_ssu_ns_dev_paths_free` 释放 `ns_dev_paths`。

**附注 NOTES**

暂无。

### ubs\_ssu\_linear\_space\_detach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_linear_space_detach(const ubs_ssu_linear_space_req_t *req);
```

**描述 DESCRIPTION**

将线性聚合的块设备卸载并释放。

对应 LINEAR 分配策略，独占挂载：仅 attacher 节点可卸载，其他节点发起卸载返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name | IN/OUT | description                                                                 |
| ---- | ------ | --------------------------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID 和聚合后的块设备名称 |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 或 dev\_name 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间由其他节点挂载，仅 attacher 节点可卸载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

无。

**附注 NOTES**

同名存在多条分配（疑似脑裂残留）导致按 name 卸载被歧义拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）时，可改用 `ubs_ssu_linear_space_detach_by_resource_uuid` 精确卸载其中一份。

### ubs\_ssu\_linear\_space\_detach\_by\_resource\_uuid

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_linear_space_detach_by_resource_uuid(const ubs_ssu_linear_space_req_t *req,
                                                     const char *resource_uuid);
```

**描述 DESCRIPTION**

按 resourceUuid 精确卸载已挂载的线性聚合块设备。按 (name, resource_uuid) 复合键精确定位账本条目卸载，跳过同名多 resourceUuid 的歧义拒绝，适用于同名多次分配（如脑裂合并遗留）场景。resource_uuid 可先通过 `ubs_ssu_alloc_info_list` 查询获得；未命中报 `UBS_ENGINE_ERR_SSU_SPACE_NOT_FOUND`。

对应 LINEAR 分配策略，独占挂载：仅 attacher 节点可卸载，其他节点发起卸载返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name | IN/OUT | description                                                                 |
| ---- | ------ | --------------------------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID 和聚合后的块设备名称 |
| resource\_uuid | IN     | 分配唯一标识，由 `ubs_ssu_space_alloc` 返回的 resource_uuid |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `resource_uuid`：不能为 NULL；长度 1~36（< UBS_SSU_MAX_UUID_LENGTH=37）；仅允许字符 [0-9a-f-]（与服务端 GenerateUuid 输出格式对齐）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name、dev\_name 或 resource\_uuid 参数超出范围 |
| UBS\_ERR\_INVALID\_ARG                 | resource\_uuid 包含非法字符，仅允许 [0-9a-f-] |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_SSU\_SPACE\_NOT\_FOUND | name 下不存在该 resourceUuid |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间由其他节点挂载，仅 attacher 节点可卸载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- `resource_uuid` 长度不能超过 `UBS_SSU_MAX_UUID_LENGTH - 1` 个字符。

**附注 NOTES**

- 与 `ubs_ssu_linear_space_detach` 的语义差异：`ubs_ssu_linear_space_detach(req)` 按 name 解析，同名多 resourceUuid（脑裂合并遗留）时被拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）；本接口按 (name, resource_uuid) 复合键精确定位，跳过歧义拒绝。
- 精确卸载解锁后即可调用 `ubs_ssu_space_free_by_resource_uuid(name, resource_uuid)` 逐份释放清理。
- Go SDK 通过 `UbsSsuLinearSpaceReq.ResourceUUID` 可选字段、Python SDK 通过 `UbsSsuLinearSpaceReq.resource_uuid` 可选字段、CLI 通过 `ubsectl-ssu detach -u` 提供同等能力（空值按 name 解析）。

### ubs\_ssu\_striped\_space\_attach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_striped_space_attach(const ubs_ssu_striped_space_req_t *req,
                                     char ***ns_dev_paths, uint32_t *ns_dev_path_cnt,
                                     char dev_path[UBS_SSU_MAX_DEV_PATH_LENGTH]);
```

**描述 DESCRIPTION**

将多个命名空间设备以条带化方式聚合为一个逻辑块设备并挂载，支持 RAID0 和 RAID5 两种级别。

对应 STRIPED 分配策略，独占挂载：同一时间仅允许一个节点挂载。仅 attacher 节点重复挂载返回 `UBS_ENGINE_ERR_ALREADY_ATTACHED`；空间被其他节点挂载时返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name              | IN/OUT | description                                                                                              |
| ----------------- | ------ | -------------------------------------------------------------------------------------------------------- |
| req               | IN     | 条带化挂载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID、聚合后的块设备名称、RAID 级别和 chunk 大小 |
| ns\_dev\_paths    | OUT    | 命名空间设备路径列表，由 SDK 内部动态分配，调用方需通过 `ubs_ssu_ns_dev_paths_free` 释放                  |
| ns\_dev\_path\_cnt | OUT    | 命名空间设备路径数量                                                                                      |
| dev\_path         | OUT    | 挂载后的聚合设备路径，调用方需分配不小于 `UBS_SSU_MAX_DEV_PATH_LENGTH` 字节的缓冲区                       |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `req->level`：仅允许 UBS_SSU_RAID0 或 UBS_SSU_RAID5
- `req->chunk_size`：仅允许 4K/16K/32K/64K/128K/256K/512K 枚举值
- `ns_dev_paths`：不能为 NULL
- `ns_dev_path_cnt`：不能为 NULL
- `dev_path`：调用方需分配不小于 UBS_SSU_MAX_DEV_PATH_LENGTH(63) 字节的缓冲区

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 参数超出范围             |
| UBS\_ERR\_INVALID\_ARG                 | level 或 chunk\_size 参数无效 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_ALREADY\_ATTACHED    | 本节点已挂载，重复挂载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间已被其他节点挂载，独占策略下无权挂载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- RAID5 至少需要 `UBS_SSU_RAID5_MIN_MEMBER_NUM` (3) 个成员设备。
- RAID5 要求 `ChunkSize` 为系统页大小（PAGE_SIZE）的整数倍且为 2 的幂，64K 页环境下仅 `UBS_SSU_CHUNK_SIZE_64K`/`128K`/`256K`/`512K` 可用，否则返回 `UBS_ERR_INVALID_ARG`（1）。
- 返回成功后需调用 `ubs_ssu_ns_dev_paths_free` 释放 `ns_dev_paths`。

**附注 NOTES**

暂无。

### ubs\_ssu\_striped\_space\_detach

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_striped_space_detach(const ubs_ssu_striped_space_req_t *req);
```

**描述 DESCRIPTION**

将条带化聚合的块设备卸载并释放。

对应 STRIPED 分配策略，独占挂载：仅 attacher 节点可卸载，其他节点发起卸载返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name | IN/OUT | description                                                                 |
| ---- | ------ | --------------------------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID、聚合后的块设备名称、RAID 级别和 chunk 大小 |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name 或 dev\_name 参数超出范围 |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间由其他节点挂载，仅 attacher 节点可卸载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

无。

**附注 NOTES**

同名存在多条分配（疑似脑裂残留）导致按 name 卸载被歧义拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）时，可改用 `ubs_ssu_striped_space_detach_by_resource_uuid` 精确卸载其中一份。

### ubs\_ssu\_striped\_space\_detach\_by\_resource\_uuid

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_striped_space_detach_by_resource_uuid(const ubs_ssu_striped_space_req_t *req,
                                                      const char *resource_uuid);
```

**描述 DESCRIPTION**

按 resourceUuid 精确卸载已挂载的条带化聚合块设备。按 (name, resource_uuid) 复合键精确定位账本条目卸载，跳过同名多 resourceUuid 的歧义拒绝，适用于同名多次分配（如脑裂合并遗留）场景。resource_uuid 可先通过 `ubs_ssu_alloc_info_list` 查询获得；未命中报 `UBS_ENGINE_ERR_SSU_SPACE_NOT_FOUND`。

对应 STRIPED 分配策略，独占挂载：仅 attacher 节点可卸载，其他节点发起卸载返回 `UBS_ENGINE_ERR_SSU_ATTACHER_MISMATCH`。

**参数 PARAMETERS**

| name | IN/OUT | description                                                                 |
| ---- | ------ | --------------------------------------------------------------------------- |
| req  | IN     | 卸载请求参数，包含存储空间标识、Host 的 NVMe Qualified Name、源 EID、聚合后的块设备名称、RAID 级别和 chunk 大小 |
| resource\_uuid | IN     | 分配唯一标识，由 `ubs_ssu_space_alloc` 返回的 resource_uuid |

**参数校验限制 VALIDATION**

- `req`：不能为 NULL
- `req->name`：长度 1~47；仅允许字符 [a-zA-Z0-9_-.:]
- `req->dev_name`：长度 1~32；仅允许字符 [a-zA-Z0-9/.-]
- `req->nqn`：可选；非空时长度 < UBS_SSU_MAX_NQN_LENGTH(69)
- `req->src_eid`：可选；留空表示由服务端自动获取本节点 EID（普通场景建议留空）；非空时须为 39 字符 EID 冒号格式（8 段 4 位十六进制，如 `be10:0123:4567:003f:89ab:cdef:0123:4567`），格式非法将拒绝；虚机场景填写虚机 EID（来源为 VM 分配/直通信息，不是 connect info 的 src_eid）
- `resource_uuid`：不能为 NULL；长度 1~36（< UBS_SSU_MAX_UUID_LENGTH=37）；仅允许字符 [0-9a-f-]（与服务端 GenerateUuid 输出格式对齐）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                  | Description                  |
| -------------------------------------- | ---------------------------- |
| UBS\_ERR\_NULL\_POINTER                | 空指针                        |
| UBS\_ERR\_OUT\_OF\_RANGE               | name、dev\_name 或 resource\_uuid 参数超出范围 |
| UBS\_ERR\_INVALID\_ARG                 | resource\_uuid 包含非法字符，仅允许 [0-9a-f-] |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED   | 连接UBSE服务端失败            |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED         | UBSE服务端鉴权不通过          |
| UBS\_ENGINE\_ERR\_NOT\_EXIST           | 存储空间不存在                |
| UBS\_ENGINE\_ERR\_SSU\_SPACE\_NOT\_FOUND | name 下不存在该 resourceUuid |
| UBS\_ENGINE\_ERR\_NO\_NEED\_DETACH     | 本节点未挂载，无需卸载报错     |
| UBS\_ENGINE\_ERR\_SSU\_ATTACHER\_MISMATCH | 空间由其他节点挂载，仅 attacher 节点可卸载 |
| UBS\_ENGINE\_ERR\_TIMEOUT              | UBSE服务端处理超时            |
| UBS\_ENGINE\_ERR\_INTERNAL             | UBSE服务端内部错误            |

**约束 CONSTRAINTS**

- `resource_uuid` 长度不能超过 `UBS_SSU_MAX_UUID_LENGTH - 1` 个字符。

**附注 NOTES**

- 与 `ubs_ssu_striped_space_detach` 的语义差异：`ubs_ssu_striped_space_detach(req)` 按 name 解析，同名多 resourceUuid（脑裂合并遗留）时被拒绝（`UBS_ENGINE_ERR_SSU_NAME_DUPLICATED`）；本接口按 (name, resource_uuid) 复合键精确定位，跳过歧义拒绝。
- 精确卸载解锁后即可调用 `ubs_ssu_space_free_by_resource_uuid(name, resource_uuid)` 逐份释放清理。
- Go SDK 通过 `UbsSsuStripedSpaceReq.ResourceUUID` 可选字段、Python SDK 通过 `UbsSsuStripedSpaceReq.resource_uuid` 可选字段、CLI 通过 `ubsectl-ssu detach -u` 提供同等能力（空值按 name 解析）。

### ubs\_ssu\_fe\_device\_list

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_fe_device_list(ubs_ub_fe_t **fe_list, uint32_t *fe_cnt);
```

**描述 DESCRIPTION**

查询系统中所有 FE 设备信息，包括每个 PFE 下的 VFE 列表。

**参数 PARAMETERS**

| name    | IN/OUT | description                                                                                          |
| ------- | ------ | ---------------------------------------------------------------------------------------------------- |
| fe\_list | OUT    | FE 设备信息列表，调用成功时由 SDK 内部动态分配，调用方需通过 `ubs_ssu_fe_device_list_free` 释放内存 |
| fe\_cnt | OUT    | FE 设备数量                                                                                          |

**参数校验限制 VALIDATION**

- `fe_list`：不能为 NULL
- `fe_cnt`：不能为 NULL

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description  |
| ------------------------------------ | ------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针        |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败  |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过 |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时  |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误  |

**约束 CONSTRAINTS**

返回成功后需调用 `ubs_ssu_fe_device_list_free` 释放 `fe_list`。

**附注 NOTES**

暂无。

### ubs\_ssu\_fe\_device\_list\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
void ubs_ssu_fe_device_list_free(ubs_ub_fe_t **fe_list, uint32_t fe_cnt);
```

**描述 DESCRIPTION**

释放 `ubs_ssu_fe_device_list` 返回的 FE 设备列表，包括列表本身及其内部动态分配的 `vfe_list` 数组。

**参数 PARAMETERS**

| name    | IN/OUT | description                                                          |
| ------- | ------ | -------------------------------------------------------------------- |
| fe\_list | IN     | `ubs_ssu_fe_device_list` 返回的列表指针                               |
| fe\_cnt | IN     | 列表元素数量，与 `ubs_ssu_fe_device_list` 输出的 `fe_cnt` 一致        |

**返回值 RETURN VALUE**

无返回值。

**错误 ERRORS**

无。

**约束 CONSTRAINTS**

`fe_cnt` 必须与 `ubs_ssu_fe_device_list` 输出的值一致。`fe_list` 为 NULL 时函数直接返回。

**附注 NOTES**

暂无。

### ubs\_ssu\_fe\_device\_alloc

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_fe_device_alloc(uint32_t upi, const ubs_ub_vfe_t *vfe,
                                uint8_t *bus_instance_guid);
```

**描述 DESCRIPTION**

将指定的虚拟功能单元绑定到目标虚拟机，使虚拟机可通过该 VFE 访问存储资源。

**参数 PARAMETERS**

| name               | IN/OUT | description                                                                                                                                                     |
| ------------------ | ------ | --------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| upi                | IN     | 租户隔离标识                                                                                                                                                    |
| vfe                | IN     | 要绑定的 VFE 信息                                                                                                                                               |
| bus\_instance\_guid | IN/OUT | 总线实例 GUID，定长字节数组，调用方需保证缓冲区至少 `UBS_SSU_GUID_LENGTH` 字节，**不允许传 NULL**；详见下方约束                                                                 |

**参数校验限制 VALIDATION**

- `upi`：无校验（uint32_t 类型）
- `vfe`：不能为 NULL
- `bus_instance_guid`：不能为 NULL；调用方需保证缓冲区至少 UBS_SSU_GUID_LENGTH(32) 字节；全 0 或非 0 均允许（全 0 表示由 ubse 内部创建）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description                              |
| ------------------------------------ | ---------------------------------------- |
| UBS\_ERR\_NULL\_POINTER              | 空指针 (bus\_instance\_guid 为 NULL 或 vfe 为 NULL) |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败                        |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过                      |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | VFE 或虚拟机不存在                        |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时                        |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误                        |

**约束 CONSTRAINTS**

`bus_instance_guid` 为 IN/OUT 复用参数：

- **IN**：全 0 (`UBS_SSU_GUID_LENGTH` 字节全为 0) 表示由 ubse 内部创建 vm busInstance 并绑定到该 VFE；非全 0 表示绑定到指定的虚拟机。
- **OUT**：操作成功后写入实际绑定的总线实例 GUID（内部创建场景下为新创建的 GUID）。
- 不允许传 NULL（OUT 需要写回）。

**附注 NOTES**

- Go/Python 端 `busInstanceGuid`/`guid` 仅作为 IN 参数（可传空字符串），实际 GUID 通过返回值传出。
- C 端因采用 IN/OUT 复用参数，不允许传 NULL，改以"全 0 缓冲区"表达"由 ubse 内部创建"的语义，与 Go/Python 端"空字符串"在协议层等价（均打包为 `UBS_SSU_GUID_LENGTH` 字节全 0）。

**样例 EXAMPLES**

```c
#include <stdio.h>
#include <string.h>
#include <ubs_engine.h>
#include <ubs_engine_ssu.h>

int main(void)
{
    int32_t ret;
    ubs_ub_vfe_t vfe = {0};
    uint8_t bus_instance_guid[UBS_SSU_GUID_LENGTH] = {0}; /* 全0表示由ubse内部创建 */

    ret = ubs_engine_client_initialize("/var/run/ubse/ubse.sock");
    if (UBS_SUCCESS != ret) {
        perror("init failed");
        return -1;
    }

    vfe.slot_id = 0;
    vfe.chip_id = 0;
    vfe.pfe_id = 1;
    vfe.vfe_id = 1;
    /* vfe_guid 需填充实际值 */

    ret = ubs_ssu_fe_device_alloc(1, &vfe, bus_instance_guid);
    if (UBS_SUCCESS != ret) {
        perror("fe device alloc failed");
        ubs_engine_client_finalize();
        return -1;
    }

    printf("bind success, bus_instance_guid set\n");

    ubs_engine_client_finalize();
    return 0;
}
```

### ubs\_ssu\_fe\_device\_free

**库 LIBRARY**

ubse-ssu-client库 (/usr/lib64/libubse-ssu-client.so),运行时依赖 libubse-client.so

**摘要 SYNOPSIS**

```c
#include <ubs_engine_ssu.h>
int32_t ubs_ssu_fe_device_free(uint32_t upi, const ubs_ub_vfe_t *vfe);
```

**描述 DESCRIPTION**

将已分配的虚拟功能单元从目标虚拟机释放，回收 VFE 设备资源。

**参数 PARAMETERS**

| name | IN/OUT | description           |
| ---- | ------ | --------------------- |
| upi  | IN     | 租户隔离标识          |
| vfe  | IN     | 要释放的 VFE 信息     |

**参数校验限制 VALIDATION**

- `upi`：无校验（uint32_t 类型）
- `vfe`：不能为 NULL
- `vfe->bind_bus_instance_guid`：不能为全 0（必须为有效的已绑定 GUID）

**返回值 RETURN VALUE**

返回 `UBS_SUCCESS` 表示成功，返回其他值表示失败，请见 `错误 ERRORS`。

**错误 ERRORS**

| Error                                | Description              |
| ------------------------------------ | ------------------------ |
| UBS\_ERR\_NULL\_POINTER              | 空指针                    |
| UBS\_ENGINE\_ERR\_CONNECTION\_FAILED | 连接UBSE服务端失败        |
| UBS\_ENGINE\_ERR\_AUTH\_FAILED       | UBSE服务端鉴权不通过      |
| UBS\_ENGINE\_ERR\_NOT\_EXIST         | VFE 或虚拟机不存在        |
| UBS\_ENGINE\_ERR\_TIMEOUT            | UBSE服务端处理超时        |
| UBS\_ENGINE\_ERR\_INTERNAL           | UBSE服务端内部错误        |

**约束 CONSTRAINTS**

无。

**附注 NOTES**

暂无。

---

## UBSE 内存控制器接口说明文档

**概述**

UBSE 内存控制器提供了一组用于管理内存借用关系的接口。这些接口支持不同类型的内存借用，包括基于 NUMA 的内存借用和基于地址的内存借用。文档中详细描述了每个接口的功能、参数和返回值。

---

### 枚举类型

#### `UbseMemStage`

表示借用关系的阶段。

| 枚举值 | 描述 |
|--------|------|
| `UBSE_NOT_EXIST` | 借用关系不存在 |
| `UBSE_CREATING` | 正在创建中 |
| `UBSE_DELETING` | 正在删除中 |
| `UBSE_EXIST` | 创建成功 |
| `UBSE_ERR_ONLY_IMPORT` | 只存在借入 |
| `UBSE_ERR_WAIT_UNEXPORT` | 等待 unexport 执行 |

#### `UbseMemBorrowType`

表示借用类型。

| 枚举值 | 描述 |
|--------|------|
| `FD_BORROW` | 文件描述符借用 |
| `NUMA_BORROW` | NUMA 借用 |
| `ADDR_BORROW` | 地址借用 |
| `SHM_BORROW` | 共享内存借用 |
| `SHM_ATTACH` | 共享内存附加 |

#### `UbseMemDistance`

表示CPU连线类型。

| 枚举值 | 描述 |
|--------|------|
| `MEM_DISTANCE_L0` | L0 对应直接 CPU 连线节点 |
| `MEM_DISTANCE_L1` | L1 对应通过 1 跳节点（暂不支持） |
| `MEM_DISTANCE_L2` | L2 对应超过 1 跳节点（暂不支持） |

---

### 结构体

#### `UbseMemResult`

表示借用结果。

| 字段 | 类型 | 描述 |
|------|------|------|
| `name` | `std::string` | 借用标识 |
| `importNodeId` | `std::string` | 借入节点 ID |
| `realSize` | `uint64_t` | 实际大小 |
| `stage` | `UbseMemStage` | 借用阶段 |

---

#### `UbseNumaMemoryDebtInfo`

表示 NUMA 内存借用账本信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `name` | `std::string` | 资源名称标识 |
| `borrowNodeId` | `std::string` | 借入节点 ID |
| `borrowSocketIdList` | `std::vector<int>` | 借入 socket ID 列表 |
| `usrInfo` | `uint8_t[UBSE_MAX_USR_INFO_LEN]` | 调用方私有数据 |
| `borrowMemId` | `std::vector<uint64_t>` | 借入内存 ID 列表 |
| `lentNodeId` | `std::string` | 借出节点 ID |
| `lentSocketIdList` | `std::vector<int>` | 借出 socket ID 列表 |
| `lentNumaIdList` | `std::vector<int16_t>` | 借出 NUMA ID 列表 |
| `lentNumaSizeList` | `std::vector<uint64_t>` | 借出 NUMA 大小列表 |
| `lentMemId` | `std::vector<uint64_t>` | 借出内存 ID 列表 |
| `size` | `uint64_t` | 总借用内存大小 |
| `remoteNumaId` | `int64_t` | 远端 NUMA ID |
| `uid` | `uid_t` | 发起借用方运行用户的 UID |
| `username` | `std::string` | 发起借用方运行用户的名称 |

---

#### `UbseNumaMemoryImportDebtInfo`

表示 NUMA 内存导入账本信息。

| 字段 | 类型 | 默认值 | 描述 |
|------|------|--------|------|
| `name` | `std::string` | - | 资源名称标识 |
| `borrowNodeId` | `std::string` | - | 借入节点 ID |
| `borrowSocketIdList` | `std::vector<int>` | - | 借入 socket ID 列表 |
| `size` | `uint64_t` | - | 总借用内存大小（字节） |
| `usrInfo` | `uint8_t[UBSE_MAX_USR_INFO_LEN]` | - | 调用方私有数据 |
| `remoteNumaId` | `int64_t` | `-1` | 远端 NUMA ID |

---

#### `UbseMemBorrower`

表示借用方信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `nodeId` | `std::string` | 节点 ID |
| `affinitySocketId` | `int` | 可选，亲和 socket ID，-1 表示无效 |
| `uid` | `uid_t` | 发起借用方运行用户的 UID |
| `username` | `std::string` | 发起借用方运行用户的名称 |

---

#### `UbseMemNumaLender`

表示 NUMA 借出方信息。

| 字段 | 类型 | 描述                                      |
|------|------|-----------------------------------------|
| `slotId` | `uint32_t` | 节点唯一标识                                  |
| `socketId` | `uint32_t` | socket ID                               |
| `numaId` | `uint64_t` | NUMA ID                                 |
| `size` | `uint64_t` | 借出内存大小<br/>单位Byte, 取值范围大于等于4\*1024*1024 |

---

#### `UbseTopoIpAddress`

表示拓扑 IP 地址。

| 字段 | 类型 | 描述 |
|------|------|------|
| `af` | `int32_t` | 地址族 |
| `ipv4` | `struct in_addr` | IPv4 地址 |
| `ipv6` | `struct in6_addr` | IPv6 地址 |

---

#### `UbseTopoNode`

表示拓扑节点。

| 字段 | 类型 | 描述 |
|------|------|------|
| `slotId` | `uint32_t` | 节点唯一标识 |
| `socketIdList` | `std::vector<int16_t>` | socket ID 列表 |
| `numaIdList` | `std::vector<int32_t>` | NUMA ID 列表 |
| `ips` | `std::vector<UbseTopoIpAddress>` | IP 地址列表 |
| `hostName` | `std::string` | 主机名 |

---

#### `UbseMemNumaDesc`

表示 NUMA 借用形成的远端 NUMA 信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `name` | `std::string` | 借用标识 |
| `numaId` | `int64_t` | 远端 NUMA ID |
| `exportNode` | `UbseTopoNode` | 借出节点 |
| `importNode` | `UbseTopoNode` | 借入节点 |
| `size` | `uint64_t` | 借用大小 |
| `usrInfo` | `uint8_t[UBSE_MAX_USR_INFO_LEN]` | 调用方私有数据 |

---

#### `UbseNodeNumaInfo`

表示节点 NUMA 信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `nodeId` | `std::string` | 节点 ID |
| `hostName` | `std::string` | 主机名 |
| `numaId` | `uint32_t` | NUMA ID |
| `socketId` | `uint32_t` | socket ID |
| `mReservedMemRatio` | `uint64_t` | 预留内存比例 |
| `memTotal` | `uint64_t` | 总内存量 |
| `memFree` | `uint64_t` | 空闲内存量 |
| `nrHugepages` | `uint64_t` | 2M 大页数量 |
| `freeHugepages` | `uint64_t` | 2M 大页空闲数量 |
| `usedHugepages` | `uint64_t` | 2M 大页已用数量 |
| `timestamp` | `uint64_t` | 数据采集的时间戳 |
| `memLent` | `uint64_t` | 借出内存量 |
| `memShared` | `uint64_t` | 共享内存量 |

---

#### `UbseMemNumaCreateOpt`

表示 NUMA 借用的可选项。

| 字段 | 类型 | 描述                                      |
|------|------|-----------------------------------------|
| `size` | `uint64_t` | 借出内存大小<br/>单位Byte, 取值范围大于等于4\*1024*1024 |
| `distance` | `UbseMemDistance` | 内存距离                                    |
| `highWatermark` | `size_t` | 内存使用量百分比                                |
| `usrInfo` | `uint8_t[UBSE_MAX_USR_INFO_LEN]` | 调用方私有数据                                 |

---

#### `UbseMemNumaCandidateOpt`

表示指定候选借出节点的 NUMA 借用可选项。继承自 `UbseMemNumaCreateOpt`。

**自有字段：**

| 字段 | 类型 | 描述 |
|------|------|------|
| `slotIds` | `std::vector<std::string>` | 候选借出节点范围 |

---

#### `UbseMemAddrBorrowLocAndSizeByPid`

表示基于 PID 的地址借用位置和大小。

| 字段 | 类型 | 默认值 | 描述                                    |
|------|------|--------|---------------------------------------|
| `addr` | `uint64_t` | `0` | 借用的进程虚拟地址                             |
| `size` | `uint64_t` | `0` | 该段地址借入大小，单位Byte |

---

#### `UbseMemProcessLender`

表示基于进程的地址借出方信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `slotId` | `uint32_t` | 节点唯一标识 |
| `socketId` | `int` | 内存申请借出方节点 socket 信息，-1 表示无效 |
| `pid` | `uint64_t` | 借出进程 PID |
| `vaLists` | `std::vector<UbseMemAddrBorrowLocAndSizeByPid>` | 借用地址段 |

---

#### `UbseMemAddrDesc`

表示基于地址借用形成的远端 NUMA 信息。

| 字段 | 类型 | 描述 |
|------|------|------|
| `name` | `std::string` | 借用标识 |
| `numaId` | `int64_t` | 远端 NUMA ID |
| `lender` | `UbseMemProcessLender` | 借出节点 |
| `importNode` | `UbseTopoNode` | 借入节点 |
| `size` | `uint64_t` | 借用大小 |

---

### 函数

#### `UbseQueryResult`

查询借用标识对应的操作结果。

```cpp
uint32_t UbseQueryResult(const std::string &name, UbseMemResult &result, UbseMemBorrowType borrowType = UbseMemBorrowType::NUMA_BORROW);
```

**参数:**

- `name`: 借用标识
- `result`: 借用结果
- `borrowType`: 借用类型，默认为 `NUMA_BORROW`

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetNumaMemDebtInfoWithNode`

返回和传入节点相关的账本信息。

```cpp
UbseResult UbseGetNumaMemDebtInfoWithNode(const std::string &nodeId, std::vector<UbseNumaMemoryDebtInfo> &debtInfos);
```

**参数:**

- `nodeId`: 节点 ID
- `debtInfos`: 借用账本对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetNumaMemDebtInfo`

返回当前集群拓扑中的所有对账完成节点的账本信息。

```cpp
UbseResult UbseGetNumaMemDebtInfo(std::vector<UbseNumaMemoryDebtInfo> &debtInfos);
```

**参数:**

- `debtInfos`: 借用账本对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetNumaMemImportDebtInfoWithLocalNode`

返回当前节点导入账本信息。本地节点账本已经从 OBMM 恢复完成则返回成功，否则返回部分成功。

```cpp
UbseResult UbseGetNumaMemImportDebtInfoWithLocalNode(std::vector<UbseNumaMemoryImportDebtInfo> &debtInfos);
```

**参数:**

- `debtInfos`: 借用账本对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetAllNodeNumaInfo`

返回所有采集到的节点相关的 NUMA 信息。

```cpp
UbseResult UbseGetAllNodeNumaInfo(std::vector<UbseNodeNumaInfo> &numaNodeInfoList);
```

**参数:**

- `numaNodeInfoList`: 节点 NUMA 对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetNodeNumaInfoByNodeId`

返回所有采集到的节点指定节点相关的 NUMA 信息。

```cpp
UbseResult UbseGetNodeNumaInfoByNodeId(const std::string &nodeId, std::vector<UbseNodeNumaInfo> &numaNodeInfoList);
```

**参数:**

- `nodeId`: 节点 ID
- `numaNodeInfoList`: 节点 NUMA 对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseMemNumaCreateWithLender`

指定借出信息，提供给插件使用 NUMA 借用。

```cpp
UbseResult UbseMemNumaCreateWithLender(const std::string &name, const UbseMemBorrower &borrower, const std::vector<UbseMemNumaLender> &lenders, uint8_t usrInfo[UBSE_MAX_USR_INFO_LEN], UbseMemNumaDesc &desc);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息
- `lenders`: 借出方信息
- `usrInfo`: 调用方私有数据
- `desc`: 借用形成的远端 NUMA 信息

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseMemNumaCreate`

提供给插件使用 NUMA 借用。

```cpp
UbseResult UbseMemNumaCreate(const std::string &name, const UbseMemBorrower &borrower, const UbseMemNumaCreateOpt &opt, UbseMemNumaDesc &desc);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息
- `opt`: 借出方信息
- `desc`: 借用形成的远端 NUMA 信息

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseMemNumaCreateWithCandidate`

指定候选借出节点，提供给插件使用 NUMA 借用。

```cpp
UbseResult UbseMemNumaCreateWithCandidate(const std::string &name, const UbseMemBorrower &borrower, const UbseMemNumaCandidateOpt &opt, UbseMemNumaDesc &desc);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息
- `opt`: 借用方信息
- `desc`: 借用形成的远端 NUMA 信息

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseMemNumaDelete`

删除指定 NUMA 远端内存。

```cpp
UbseResult UbseMemNumaDelete(const std::string &name, const UbseMemBorrower &borrower);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息

**返回值:**

- `UBSE_OK`: 成功
- 其他：失败，详见 `ubse_error.h`

> 备注：除了 `UBSE_OK` 外，以下返回值可以视为归还成功
>
> - `UBSE_ERR_UNIMPORT_SUCCESS` 表示归还导入成功、归还导出失败，后续对账回收。
> - `UBSE_ERR_NOT_EXIST` 表示借用关系不存在。

---

#### `UbseMemAddrCreate`

提供给插件使用地址借用。

```cpp
UbseResult UbseMemAddrCreate(const std::string &name, const UbseMemBorrower &borrower, const UbseMemProcessLender &lender, uint32_t flag, UbseMemAddrDesc &desc);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息
- `lender`: 借出方信息
- `flag`: 额外的内存借用属性
- `desc`: 借用形成的远端 NUMA 信息

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseMemAddrDelete`

删除地址借用。

```cpp
UbseResult UbseMemAddrDelete(const std::string &name, const UbseMemBorrower &borrower);
```

**参数:**

- `name`: 借用标识
- `borrower`: 借用方信息

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

> 备注：除了 `UBSE_OK` 外，以下返回值可以视为归还成功
>
> - `UBSE_ERR_UNIMPORT_SUCCESS` 表示归还导入成功、归还导出失败，后续对账回收。
> - `UBSE_ERR_NOT_EXIST` 表示借用关系不存在。

---

#### `UbseMemDebtCircleCheck`

检查借用是否成环。

```cpp
UbseResult UbseMemDebtCircleCheck(const std::string &srcNodeId, const std::string &dstNodeId, bool &isCircle);
```

**参数:**

- `srcNodeId`: 借入 NodeId
- `dstNodeId`: 借出 NodeId
- `isCircle`: 是否成环

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

#### `UbseGetAddrMemDebtInfoWithNode`

返回和传入节点相关的地址借用账本信息。传入节点对账完成则返回成功，传入节点未对账完成，如果剩余节点全部对账完成返回成功，否则返回部分成功。

```cpp
UbseResult UbseGetAddrMemDebtInfoWithNode(const std::string &nodeId, std::vector<UbseMemAddrDesc> &debtInfos);
```

**参数:**

- `nodeId`: 节点 ID
- `debtInfos`: 地址借用账本对象集合

**返回值:**

- `UBSE_OK`: 成功
- 其他: 失败，详见 `ubse_error.h`

---

### 常量

#### `UBSE_MAX_USR_INFO_LEN`

调用方私有数据的最大长度。

```cpp
static constexpr uint32_t UBSE_MAX_USR_INFO_LEN = 32;
```

---

#### `UBSE_MEM_FLAG_NO_WR_DELAY`

非写接力模式标志。

```cpp
#define UBSE_MEM_FLAG_NO_WR_DELAY 0x1
```

---

### 总结

UBSE 内存控制器提供了一组丰富的接口，用于管理内存借用关系。通过这些接口，可以方便地进行 NUMA 和地址借用，同时支持查询和删除操作。
