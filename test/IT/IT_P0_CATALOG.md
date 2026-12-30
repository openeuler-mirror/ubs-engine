# IT P0 用例清单

> P0 = 接口自身正确性：功能通不通、字段对不对、异常处不处理、边界值对不对。

---

## 一、场景一览

| 场景目录 | 场景类 | 节点 | 组网 |
|----------|--------|------|------|
| `tongsuan_1d_single_node` | `Tongsuan1dFullMeshSingleNodeScenario` | 1 | CLOS (MeshType=8) |
| `tongsuan_1d_two_nodes` | `Tongsuan1dFullMeshTwoNodesScenario` | 2 | CLOS |
| `tongsuan_1d_four_nodes` | `Tongsuan1dFullMeshFourNodesScenario` | 4 | CLOS |
| `zhisuan_npu_single_node` | `ZhisuanNpuSingleNodeScenario` | 1 | 智算 NPU |

---

## 二、SDK 接口 P0 用例

### 2.1 Client

#### ubs_engine_client_initialize

```
int32_t ubs_engine_client_initialize(const char* ubs_engine_uds_path)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `ubs_engine_uds_path` | UDS 路径，NULL 走默认，长度 ≤ 107 |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参 | 预期 |
|------|--------|------|------|------|
| P0-Init-Ok-01 | 默认路径初始化 | 单节点 | path=NULL | 返回 `UBS_SUCCESS` |
| P0-Init-Ok-02 | 指定路径初始化 | 单节点 | path=有效UDS | 返回 `UBS_SUCCESS` |
| P0-Init-OverLen-01 | 路径超长 | 单节点 | path长度>107 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-Init-BadParam-01 | 路径不存在 | 单节点 | 无效路径 | init 返回 SUCCESS（延迟连接），后续 SDK 调用连接失败 |

#### ubs_engine_client_finalize

```
void ubs_engine_client_finalize(void)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | — | 无 |
| 返回 | `void` | — |

| 编号 | 用例名 | 场景 | 入参 | 预期 |
|------|--------|------|------|------|
| P0-Fin-Ok-01 | 正常销毁 | 单节点 | — | 调用不崩溃，之后 SDK 接口返回未初始化错误 |

---

### 2.2 Topo

#### ubs_topo_node_list

```
int32_t ubs_topo_node_list(ubs_topo_node_t** node_list, uint32_t* node_cnt)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | — | 无 |
| 出参 | `node_list` | `ubs_topo_node_t**`，接口内 malloc，调用方释放 |
| 出参 | `node_cnt` | `uint32_t*`，填充节点数量 |
| 返回 | `int32_t` | 错误码 |

**ubs_topo_node_t** (出参结构体):

| 字段 | 类型 | 说明 |
|------|------|------|
| `slot_id` | `uint32_t` | 节点唯一标识 |
| `host_name` | `char[]` | 主机名 |
| `socket_id[2]` | `uint32_t[2]` | socket id 数组 |
| `numa_ids[2][4]` | `uint32_t[2][4]` | 每 socket 下的 NUMA id |
| `ips[50]` | `ubs_topo_ip_address_t[50]` | IP 地址列表 (af/ipv4/ipv6) |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NodeList-Ok-01 | 单节点查询 | 单节点 | `*node_cnt==1`; `slot_id>0`; `host_name` 非空; `socket_id`/`numa_ids` 与 LCNE 一致; `ips` 中至少有一个合法 IP（IPv4: `s_addr != 0`，IPv6: 非全零） | `UBS_SUCCESS` |
| P0-NodeList-Ok-02 | 多节点查询 | 双/四节点 | `*node_cnt==N`; 各节点 `slot_id` 互不相同; `socket_id`/`numa_ids` 与 LCNE 一致，`ips` 中至少有一个合法 IP（IPv4: `s_addr != 0`，IPv6: 非全零） | `UBS_SUCCESS` |
| P0-NodeList-NullPtr-01 | 空指针 | 单节点 | node_list=NULL | `UBS_ERR_NULL_POINTER` |

#### ubs_topo_node_local_get

```
int32_t ubs_topo_node_local_get(ubs_topo_node_t* node)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | — | 无 |
| 出参 | `node` | `ubs_topo_node_t*`，调用方分配，接口填充 |
| 返回 | `int32_t` | 错误码 |

出参结构体同 `ubs_topo_node_t`，额外要求 `slot_id == 本节点`。

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-LocalGet-Ok-01 | 查询本节点 | 单/四节点 | `slot_id`/`host_name`/`socket_id` 与 LCNE 一致 | `UBS_SUCCESS` |
| P0-LocalGet-NullPtr-01 | 空指针 | 单节点 | node=NULL | `UBS_ERR_NULL_POINTER` |

#### ubs_topo_link_list

```
int32_t ubs_topo_link_list(ubs_topo_link_t** cpu_links, uint32_t* cpu_link_cnt)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | — | 无 |
| 出参 | `cpu_links` | `ubs_topo_link_t**`，接口内 malloc，调用方释放 |
| 出参 | `cpu_link_cnt` | `uint32_t*`，填充链路数量 |
| 返回 | `int32_t` | 错误码 |

**ubs_topo_link_t** (出参结构体):

| 字段 | 类型 | 说明 |
|------|------|------|
| `slot_id` | `uint32_t` | 本端节点 |
| `socket_id` | `uint32_t` | 本端 socket |
| `port_id` | `uint32_t` | 本端端口 |
| `peer_slot_id` | `uint32_t` | 对端节点 |
| `peer_socket_id` | `uint32_t` | 对端 socket |
| `peer_port_id` | `uint32_t` | 对端端口 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-LinkList-Ok-01 | 链路查询 | 双/四节点 | `*cpu_link_cnt>0`; `slot_id`/`peer_slot_id` 有效; 与 LCNE 一致 | `UBS_SUCCESS` |
| P0-LinkList-Fld-01 | 字段校验 | 双节点 | `socket_id`/`port_id`/`peer_socket_id`/`peer_port_id` 非空 | `UBS_SUCCESS` |
| P0-LinkList-NullPtr-01 | 空指针 | 双节点 | cpu_links=NULL | `UBS_ERR_NULL_POINTER` |

---

### 2.3 Mem FD

#### ubs_mem_fd_create

```
int32_t ubs_mem_fd_create(const char* name, uint64_t size, const ubs_mem_fd_owner_t* owner,
                          mode_t mode, ubs_mem_distance_t distance, ubs_mem_fd_desc_t* fd_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64，仅字母数字 `.:-_` |
| 入参 | `size` | 借用大小，≥ 4MB |
| 入参 | `owner` | 属主信息 (uid/gid/pid)，可为 NULL |
| 入参 | `mode` | 权限位 |
| 入参 | `distance` | 距离级别 L0/L1/L2 |
| 出参 | `fd_desc` | `ubs_mem_fd_desc_t*`，调用方分配 |

**ubs_mem_fd_desc_t**:

| 字段 | 类型 | 校验方式 |
|------|------|----------|
| `name[65]` | `char[65]` | strcmp == 输入 name |
| `memid_cnt` | `uint32_t` | == ceil(mem_size / unit_size) |
| `memids[2048]` | `uint64_t[2048]` | 非空 |
| `mem_size` | `uint64_t` | == 输入 size |
| `unit_size` | `size_t` | > 0 |
| `export_node` | `ubs_topo_node_t` | slot_id 有效且 ≠ import_node.slot_id（ips 字段无效） |
| `import_node` | `ubs_topo_node_t` | slot_id == 本节点 |
| `mem_stage` | `ubs_mem_stage` | ∈ {UBSE_CREATING(1), UBSE_EXIST(3)} |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdCreate-Ok-01 | 标准创建 | 双/四节点 | owner=NULL, mode=0, distance=L0, size=129MB; `mem_stage∈{CREATING,EXIST}`, `mem_size==129MB`, `memid_cnt==ceil(mem_size/unit_size)`, `memids` 非零, `unit_size>0`, `import_node.slot_id==本节点`, `export_node.slot_id>0`, `export_node.slot_id≠import_node.slot_id` | `UBS_SUCCESS` |
| P0-FdCreate-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-FdCreate-InvalidChar-01 | name 非法字符 | 双节点 | name="it_p0_fd_inv@lid!" | `UBS_ERR_INVALID_ARG` |
| P0-FdCreate-InvalidVal-01 | size < 4MB | 双节点 | size=1MB | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-FdCreate-InvalidVal-02 | size > 256GB | 双/四节点 | size=257GB; 超过 `UBS_MEM_MAX_MEMID_NUM * 128MB` | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-FdCreate-NullPtr-01 | 空指针 | 双节点 | name=NULL 或 fd_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-FdCreate-Dup-01 | 同名重复 | 双节点 | 同名再调一次 | `UBS_ENGINE_ERR_EXISTED` |
| P0-FdCreate-BoundMin-01 | size=4MB | 双节点 | size=4MB; `mem_stage∈{CREATING,EXIST}`, `mem_size==4MB`, `memid_cnt==ceil(mem_size/unit_size)`, `import_node.slot_id==本节点` | `UBS_SUCCESS` |
| P0-FdCreate-BoundMax-01 | name=64字节 | 双节点 | name=64 字节; `mem_stage∈{CREATING,EXIST}`, `name==输入`, `import_node.slot_id==本节点` | `UBS_SUCCESS` |

#### ubs_mem_fd_create_with_lender

```
int32_t ubs_mem_fd_create_with_lender(const char* name, const ubs_mem_fd_owner_t* owner,
    mode_t mode, const ubs_mem_lender_t* lender, uint32_t lender_cnt, ubs_mem_fd_desc_t* fd_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 入参 | `owner` | 属主，可为 NULL |
| 入参 | `mode` | 权限位 |
| 入参 | `lender` | `ubs_mem_lender_t*`，借出方描述数组，字段见下表 |
| 入参 | `lender_cnt` | 借出方数量，1~4 |
| 出参 | `fd_desc` | `ubs_mem_fd_desc_t*`，字段校验同 ubs_mem_fd_create，额外要求 `export_node.slot_id == lender.slot_id` |

**`ubs_mem_lender_t` 字段说明**

| 字段 | 类型 | 说明 |
|------|------|------|
| `lender_size` | `uint64_t` | 借出内存大小，≥ 4MB |
| `slot_id` | `uint32_t` | 借出节点 slot_id |
| `socket_id` | `uint32_t` | 借出节点 socket_id，通过 TopoLinkList 获取 peer_socket_id |
| `numa_id` | `uint32_t` | 借出节点 numa_id，通过 TopoNodeList 匹配 socket 后取 numa_ids |
| `port_id` | `uint32_t` | 借出链路 port_id，通过 TopoLinkList 获取 peer_port_id |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdCreateLender-Ok-01 | 指定借出节点 | 双/四节点 | owner=NULL, mode=0, lender={slot_id=非本节点, socket_id/numa_id/port_id由topo获取, size=129MB}, lender_cnt=1; `mem_stage∈{CREATING,EXIST}`, `mem_size==129MB`, `memid_cnt==ceil(mem_size/unit_size)`, `memids` 非零, `unit_size>0`, `export_node.slot_id==lender.slot_id`, `import_node.slot_id==本节点`, `export_node.slot_id≠import_node.slot_id` | `UBS_SUCCESS` |
| P0-FdCreateLender-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-FdCreateLender-InvalidVal-01 | lender_size < 4MB | 双节点 | lender.lender_size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-FdCreateLender-InvalidVal-02 | lender_size > 256GB | 双/四节点 | lender.lender_size=257GB | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-FdCreateLender-NullPtr-01 | lender=NULL | 双节点 | lender=NULL, lender_cnt=1 | `UBS_ERR_NULL_POINTER` |
| P0-FdCreateLender-NullPtr-02 | name/fd_desc=NULL | 双节点 | name=NULL 或 fd_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-FdCreateLender-BadParam-01 | 不存在的 slot_id | 双节点 | lender.slot_id=999 | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-FdCreateLender-Dup-01 | 同名重复 | 双节点 | 同名再调 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_fd_create_with_candidate

```
int32_t ubs_mem_fd_create_with_candidate(const char* name, uint64_t size,
    const ubs_mem_fd_owner_t* owner, mode_t mode, const uint32_t* slot_ids, uint32_t slot_cnt,
    ubs_mem_fd_desc_t* fd_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 入参 | `size` | 借用大小 |
| 入参 | `owner` | 属主，可为 NULL |
| 入参 | `mode` | 权限位 |
| 入参 | `slot_ids` | 候选节点 slot_id 数组 |
| 入参 | `slot_cnt` | 候选节点数量 |
| 出参 | `fd_desc` | `ubs_mem_fd_desc_t*`，额外要求 `export_node.slot_id ∈ slot_ids[]` |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdCreateCandidate-Ok-01 | 指定候选节点 | 双/四节点 | owner=NULL, mode=0, size=129MB, slot_ids={双:2 / 四:3,4}; `mem_stage∈{CREATING,EXIST}`, `mem_size==129MB`, `memid_cnt==ceil(mem_size/unit_size)`, `memids` 非零, `unit_size>0`, `export_node.slot_id∈slot_ids`, `import_node.slot_id==本节点`, `export_node.slot_id≠import_node.slot_id` | `UBS_SUCCESS` |
| P0-FdCreateCandidate-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-FdCreateCandidate-InvalidVal-01 | size < 4MB | 双节点 | size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-FdCreateCandidate-InvalidVal-02 | size > 256GB | 双/四节点 | size=257GB | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-FdCreateCandidate-NullPtr-01 | 空指针 | 双节点 | name=NULL 或 fd_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-FdCreateCandidate-BadParam-01 | 不存在的 slot_id | 双节点 | slot_ids={999} | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-FdCreateCandidate-Dup-01 | 同名重复 | 双/四节点 | 同名再调；四节点候选为节点3和4 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_fd_permission

```
int32_t ubs_mem_fd_permission(const char* name, const ubs_mem_fd_owner_t* owner, mode_t mode)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 入参 | `owner` | 新属主信息 (uid/gid/pid) |
| 入参 | `mode` | 新权限位 |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdPerm-NotExist-01 | name 不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |


#### ubs_mem_fd_get

```
int32_t ubs_mem_fd_get(const char* name, ubs_mem_fd_desc_t* fd_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 出参 | `fd_desc` | `ubs_mem_fd_desc_t*`，字段同上 `fd_create` 出参 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdGet-Ok-01 | 查询存在的FD并校验字段 | 双节点 | 先创建FD，创建NUMA后查询 | `UBS_SUCCESS` |
| P0-FdGet-NotExist-01 | 查询不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-FdGet-NullPtr-01 | 空指针 | 双节点 | fd_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-FdGet-OverLen-01 | name超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_fd_list

```
int32_t ubs_mem_fd_list(ubs_mem_fd_desc_t** fd_descs, uint32_t* fd_desc_cnt)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 出参 | `fd_descs` | `ubs_mem_fd_desc_t[]`，接口内 malloc |
| 出参 | `fd_desc_cnt` | `uint32_t*`，fd 数量 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdList-Ok-01 | 空/有 fd 时 list + 字段校验 | 双节点 | ① 空 list 验证接口可达；② 创建2个FD后 list，逐条校验 `mem_stage∈{CREATING,EXIST}`、`mem_size`、`memid_cnt==ceil(mem_size/unit_size)`、`unit_size>0`、`import_node.slot_id==本节点`、`export_node.slot_id>0`、`export≠import`；③ 验证创建的FD均在列表中且 `mem_size` 一致 | `UBS_SUCCESS`; 空/有均可调通；`fd_cnt≥2`; 字段正确 |
| P0-FdList-NullPtr-01 | 空指针 | 双节点 | descs=NULL | `UBS_ERR_NULL_POINTER` |

#### ubs_mem_fd_delete

```
int32_t ubs_mem_fd_delete(const char* name)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdDel-Ok-01 | 创建后删除 | 双节点 | 正常 name | `UBS_SUCCESS`; 删除后 get 返回不存在 |
| P0-FdDel-NotExist-01 | 删除不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-FdDel-Dup-01 | 重复删除 | 双节点 | 同名再删 | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-FdDel-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_fd_get_memid_by_import

```
int32_t ubs_mem_fd_get_memid_by_import(const char* name, uint64_t import_memid,
                                       ubs_mem_export_memid_t* mem_info)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 入参 | `import_memid` | 导入端 memid |
| 出参 | `mem_info` | `ubs_mem_export_memid_t*` |

**ubs_mem_export_memid_t**:

| 字段 | 类型 | 说明 |
|------|------|------|
| `export_slot_id` | `uint32_t` | 导出节点 slot_id |
| `export_memid` | `uint64_t` | 导出端内存块标识 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdMemidByImport-Ok-01 | 正常查询 | 双节点 | 创建FD(129MB, lender={slot_id=节点2, topo}), 用 fdDesc.memids[0] 作为 import_memid 查询; 出参: `export_slot_id==lender.slot_id`, `export_memid>0` | `UBS_SUCCESS` |
| P0-FdMemidByImport-NotExist-01 | name 不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-FdMemidByImport-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-FdMemidByImport-NotExistMemId-01 | 不存在的 memId | 双节点 | 创建FD后用不存在的 import_memid 查询 | `UBS_ENGINE_ERR_NOT_EXIST` |

#### ubs_mem_fd_fault_register

```
int32_t ubs_mem_fd_fault_register(ubs_mem_fd_fault_handler handler)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `handler` | 故障回调函数指针，可为 NULL |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-FdFaultReg-NullPtr-01 | NULL handler | 单节点 | handler=NULL | `UBS_ERR_NULL_POINTER` |

---

### 2.4 Mem NUMA

#### ubs_mem_numastat_get

```
int32_t ubs_mem_numastat_get(uint32_t slot_id, ubs_mem_numastat_t** numa_mems, uint32_t* numa_mem_cnt)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `slot_id` | 目标节点 slot_id |
| 出参 | `numa_mems` | `ubs_mem_numastat_t[]`，接口内 malloc，调用方需 free |
| 出参 | `numa_mem_cnt` | `uint32_t*`，numa 信息数量，范围 [0, UBS_TOPO_NUMA_NUM] |

**ubs_mem_numastat_t**:

| 字段 | 类型 | 校验方式 |
|------|------|----------|
| `slot_id` | `uint32_t` | == 入参 |
| `socket_id` | `uint32_t` | 有效值 |
| `numa_id` | `uint32_t` | 有效值 |
| `numa_type` | `ubs_mem_numa_type_t` | NUMA_LOCAL / NUMA_REMOTE |
| `mem_lend_ratio` | `uint32_t` | 0~100 |
| `mem_total` | `uint64_t` | > 0 |
| `mem_free` | `uint64_t` | ≤ mem_total |
| `huge_pages_2M` | `uint32_t` | ≥ 0 |
| `free_huge_pages_2M` | `uint32_t` | ≤ huge_pages_2M |
| `huge_pages_1G` | `uint32_t` | ≥ 0 |
| `free_huge_pages_1G` | `uint32_t` | ≤ huge_pages_1G |
| `mem_borrow` | `uint64_t` | ≥ 0 |
| `mem_lend` | `uint64_t` | ≥ 0 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaStatGet-Fld-01 | 字段校验 | 单节点 | `slot_id=本节点`; 出参 `numa_mems!=NULL`、`numa_mem_cnt>0`; 逐条校验 `slot_id==入参`、`socket_id`有效、`numa_id`有效、`numa_type∈{NUMA_LOCAL,NUMA_REMOTE}`、`mem_lend_ratio∈[0,100]`、`mem_total>0`、`mem_free≤mem_total`、`free_huge_pages_2M≤huge_pages_2M`、`free_huge_pages_1G≤huge_pages_1G`、`mem_borrow≥0`、`mem_lend≥0` | `UBS_SUCCESS` |
| P0-NumaStatGet-NotExist-01 | 不存在的 slot_id | 单节点 | `slot_id=9999` | `UBS_ENGINE_ERR_NODE_NOT_EXISTS` |
| P0-NumaStatGet-NullPtr-01 | 空指针 | 单节点 | `numa_mems=NULL`; `numa_mem_cnt=NULL` | `UBS_ERR_NULL_POINTER` |

#### ubs_mem_numa_create

```
int32_t ubs_mem_numa_create(const char* name, uint64_t size, ubs_mem_distance_t distance,
                            ubs_mem_numa_desc_t* numa_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 入参 | `size` | 借用大小，≥ 4MB |
| 入参 | `distance` | 距离级别 |
| 出参 | `numa_desc` | `ubs_mem_numa_desc_t*` |

**ubs_mem_numa_desc_t**:

| 字段 | 类型 | 校验方式 |
|------|------|----------|
| `name[65]` | `char[65]` | strcmp == 输入 name |
| `numaid` | `int64_t` | ≥ 0 |
| `export_node` | `ubs_topo_node_t` | slot_id 有效且 ≠ import_node.slot_id（ips 字段无效） |
| `import_node` | `ubs_topo_node_t` | slot_id == 本节点 |
| `size` | `uint64_t` | == 输入 size |
| `mem_stage` | `ubs_mem_stage` | ∈ {UBSE_CREATING(1), UBSE_EXIST(3)} |
| `usrInfo[32]` | `uint8_t[32]` | — |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaCreate-Ok-01 | 标准创建 | 双/四节点 | distance=L0, size=129MB; `mem_stage∈{CREATING,EXIST}`, `size==129MB`, `numaid≥0`, `import_node.slot_id==本节点`, `export_node.slot_id>0`, `export_node.slot_id≠import_node.slot_id`, `name==输入` | `UBS_SUCCESS` |
| P0-NumaCreate-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-NumaCreate-InvalidChar-01 | name 非法字符 | 双节点 | name="it_p0_numa_inv@lid!" | `UBS_ERR_INVALID_ARG` |
| P0-NumaCreate-InvalidVal-01 | size < 4MB | 双节点 | size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-NumaCreate-Dup-01 | 同名重复 | 双节点 | 同名再调 | `UBS_ENGINE_ERR_EXISTED` |
| P0-NumaCreate-NullPtr-01 | 空指针 | 双节点 | name=NULL 或 numa_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-NumaCreate-BoundMin-01 | size=4MB | 双节点 | size=4MB; `mem_stage∈{CREATING,EXIST}`, `size==4MB`, `import_node.slot_id==本节点` | `UBS_SUCCESS` |
| P0-NumaCreate-BoundMax-01 | name=64字节 | 双节点 | name=64 字节; `mem_stage∈{CREATING,EXIST}`, `name==输入`, `import_node.slot_id==本节点` | `UBS_SUCCESS` |

#### ubs_mem_numa_create_with_lender

```
int32_t ubs_mem_numa_create_with_lender(const char* name, const ubs_mem_lender_t* lender,
    uint32_t lender_cnt, ubs_mem_numa_desc_t* numa_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 入参 | `lender` | `ubs_mem_lender_t*`，借出方描述数组，字段见下表 |
| 入参 | `lender_cnt` | 借出方数量，1~4 |
| 出参 | `numa_desc` | `ubs_mem_numa_desc_t*`，额外要求 `export_node.slot_id == lender.slot_id`，`export_node.socket_id 包含 lender.socket_id` |

**`ubs_mem_lender_t` 字段说明**

| 字段 | 类型 | 说明 |
|------|------|------|
| `lender_size` | `uint64_t` | 借出内存大小，≥ 4MB |
| `slot_id` | `uint32_t` | 借出节点 slot_id |
| `socket_id` | `uint32_t` | 借出节点 socket_id，通过 TopoLinkList 获取 peer_socket_id |
| `numa_id` | `uint32_t` | 借出节点 numa_id，通过 TopoNodeList 匹配 socket 后取 numa_ids |
| `port_id` | `uint32_t` | 借出链路 port_id，通过 TopoLinkList 获取 peer_port_id |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaCreateLender-Ok-01 | 指定借出节点 | 双/四节点 | lender={slot_id=非本节点, socket_id/numa_id/port_id由topo获取, size=129MB}, lender_cnt=1; `mem_stage∈{CREATING,EXIST}`, `size==129MB`, `numaid≥0`, `export_node.slot_id==lender.slot_id`, `export_node.socket_id包含lender.socket_id`, `import_node.slot_id==本节点`, `export_node.slot_id≠import_node.slot_id`, `name==输入` | `UBS_SUCCESS` |
| P0-NumaCreateLender-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-NumaCreateLender-InvalidVal-01 | lender_size < 4MB | 双节点 | lender.lender_size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-NumaCreateLender-NullPtr-01 | lender=NULL | 双节点 | lender=NULL, lender_cnt=1 | `UBS_ERR_NULL_POINTER` |
| P0-NumaCreateLender-NullPtr-02 | name/numa_desc=NULL | 双节点 | name=NULL 或 numa_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-NumaCreateLender-BadParam-01 | 不存在的 slot_id | 双节点 | lender.slot_id=999 | `UBS_ENGINE_ERR_LINK_NOT_EXIST` |
| P0-NumaCreateLender-Dup-01 | 同名重复 | 双节点 | 同名再调 | `UBS_ENGINE_ERR_EXISTED` |
| P0-NumaCreateLender-BoundMax-01 | lender_cnt=4 | 双节点 | lender_cnt=4; `export_node.slot_id==lender.slot_id`, `import_node.slot_id==本节点` | `UBS_SUCCESS` |

#### ubs_mem_numa_create_with_candidate

```
int32_t ubs_mem_numa_create_with_candidate(const char* name, uint64_t size,
    const uint32_t* slot_ids, uint32_t slot_cnt, ubs_mem_numa_desc_t* numa_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 入参 | `size` | 借用大小，≥ 4MB |
| 入参 | `slot_ids` | 候选节点 slot_id 数组 |
| 入参 | `slot_cnt` | 候选节点数量 |
| 出参 | `numa_desc` | `ubs_mem_numa_desc_t*`，额外要求 `export_node.slot_id ∈ slot_ids[]` |

**ubs_mem_numa_desc_t**:

| 字段 | 类型 | 校验方式 |
|------|------|----------|
| `name[65]` | `char[65]` | strcmp == 输入 name |
| `numaid` | `int64_t` | ≥ 0 |
| `export_node` | `ubs_topo_node_t` | slot_id 有效且 ≠ import_node.slot_id（ips 字段无效） |
| `import_node` | `ubs_topo_node_t` | slot_id == 本节点 |
| `size` | `uint64_t` | == 输入 size |
| `mem_stage` | `ubs_mem_stage` | ∈ {UBSE_CREATING(1), UBSE_EXIST(3)} |
| `usrInfo[32]` | `uint8_t[32]` | — |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaCreateCandidate-Ok-01 | 指定候选节点 | 双/四节点 | size=129MB, slot_ids={双:2 / 四:3,4}; `mem_stage∈{CREATING,EXIST}`, `size==129MB`, `numaid≥0`, `export_node.slot_id∈slot_ids`, `import_node.slot_id==本节点`, `export_node.slot_id≠import_node.slot_id`, `name==输入` | `UBS_SUCCESS` |
| P0-NumaCreateCandidate-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-NumaCreateCandidate-InvalidVal-01 | size < 4MB | 双节点 | size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-NumaCreateCandidate-NullPtr-01 | 空指针 | 双节点 | name=NULL 或 numa_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-NumaCreateCandidate-BadParam-01 | 不存在的 slot_id | 双节点 | slot_ids={999} | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-NumaCreateCandidate-Dup-01 | 同名重复 | 双/四节点 | 同名再调；四节点候选为节点3和4 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_numa_get

```
int32_t ubs_mem_numa_get(const char* name, ubs_mem_numa_desc_t* numa_desc)
```

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaGet-Ok-01 | 创建后查询成功 | 双节点 | 创建NUMA后查询 | `UBS_SUCCESS` |
| P0-NumaGet-NotExist-01 | 查询不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-NumaGet-NullPtr-01 | 空指针 | 双节点 | numa_desc=NULL | `UBS_ERR_NULL_POINTER` |
| P0-NumaGet-OverLen-01 | name超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_numa_list

```
int32_t ubs_mem_numa_list(ubs_mem_numa_desc_t** numa_descs, uint32_t* numa_desc_cnt)
```

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaList-Ok-01 | 空时查询+创建后查询 | 双节点 | 空时调用验证接口可用；创建2个NUMA后查询，逐条校验 `mem_stage∈{CREATING,EXIST}`, `size>0`, `numaid≥0`, `import_node.slot_id==本节点`, `export_node.slot_id>0`, `export_node.slot_id≠import_node.slot_id`；创建的2个NUMA在列表中且size一致 | `UBS_SUCCESS` |
| P0-NumaList-NullPtr-01 | 空指针 | 双节点 | descs=NULL 或 cnt=NULL | `UBS_ERR_NULL_POINTER` |

#### ubs_mem_numa_delete

```
int32_t ubs_mem_numa_delete(const char* name)
```

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaDel-Ok-01 | 创建后删除 | 双节点 | 正常 name | `UBS_SUCCESS`; 删除后 get 返回不存在 |
| P0-NumaDel-NotExist-01 | 删除不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-NumaDel-Dup-01 | 重复删除 | 双节点 | 同名再删 | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-NumaDel-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_numa_get_memid_by_import

```
int32_t ubs_mem_numa_get_memid_by_import(const char* name, uint64_t import_memid,
                                          ubs_mem_export_memid_t* mem_info)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 入参 | `import_memid` | 导入端 memid |
| 出参 | `mem_info` | `ubs_mem_export_memid_t*`，导出端 mem 信息 |

**ubs_mem_export_memid_t**:

| 字段 | 类型 | 说明 |
|------|------|------|
| `export_slot_id` | `uint32_t` | 导出节点 slot_id |
| `export_memid` | `uint64_t` | 导出端内存块标识 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaMemidByImport-NotExist-01 | name 不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-NumaMemidByImport-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-NumaMemidByImport-NotExistMemId-01 | 不存在的 memId | 双节点 | 创建后用不存在的 import_memid 查询 | `UBS_ENGINE_ERR_NOT_EXIST` |

#### ubs_mem_numa_fault_register

```
int32_t ubs_mem_numa_fault_register(ubs_mem_numa_fault_handler handler)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `handler` | 故障回调函数指针，类型 `int32_t (*)(const char* name, uint64_t numaid, ubs_mem_fault_type_t type)`，可为 NULL |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-NumaFaultReg-NullPtr-01 | NULL handler | 单节点 | handler=NULL | `UBS_ERR_NULL_POINTER` |

---

### 2.5 Mem SHM

#### ubs_mem_shm_create

```
int32_t ubs_mem_shm_create(const char* name, uint64_t size, uint8_t usr_info[32], uint64_t flag,
                           const ubs_mem_nodes_t* region, const ubs_mem_nodes_t* provider)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，最大长度64字节（不含结尾字符`\0`） |
| 入参 | `size` | 借用大小，单位Byte，≥ 4MB |
| 入参 | `usr_info` | 调用方私有数据，32字节 |
| 入参 | `flag` | 额外的内存借用属性 |
| 入参 | `region` | `ubs_mem_nodes_t*`，使用共享内存的节点范围，NULL表示全量节点 |
| 入参 | `provider` | `ubs_mem_nodes_t*`，资源提供方节点范围，NULL表示不指定 |

**ubs_mem_shm_desc_t**:

| 字段 | 类型 | 校验方式 |
|------|------|----------|
| `name[65]` | `char[65]` | strcmp == 输入 name |
| `mem_size` | `uint64_t` | == 输入 size |
| `unit_size` | `size_t` | > 0 |
| `export_node` | `ubs_topo_node_t` | slot_id 有效 |
| `usr_info[32]` | `uint8_t[32]` | — |
| `import_desc_cnt` | `uint32_t` | 每个 attach 的节点 +1 |
| `mem_stage` | `ubs_mem_stage` | ∈ {UBSE_CREATING(1), UBSE_EXIST(3)} |
| `import_desc` | `ubs_mem_shm_import_desc_t*` | 导入描述符数组，每条 `memid_cnt==ceil(mem_size/unit_size)` |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmCreate-Ok-01 | 标准创建 | 双/四节点 | 双节点: region={1,2}; 四节点: region={3,4}; provider=NULL; `mem_stage∈{CREATING,EXIST}`, `mem_size==128MB`, `unit_size>0`, `export_node.slot_id>0`, `export_node.slot_id∈region` | `UBS_SUCCESS` |
| P0-ShmCreate-SingleNode-Ok-01 | 单节点创建 | 单节点 | region={1}; provider=NULL; `mem_stage∈{CREATING,EXIST}`, `mem_size==128MB`, `unit_size>0`, `export_node.slot_id==1` | `UBS_SUCCESS` |
| P0-ShmCreate-Provider-Ok-01 | 指定provider创建 | 双节点 | region={1,2}, provider={2}; `mem_stage∈{CREATING,EXIST}`, `mem_size==128MB`, `unit_size>0`, `export_node.slot_id>0`, `export_node.slot_id∈provider` | `UBS_SUCCESS` |
| P0-ShmCreate-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-ShmCreate-InvalidChar-01 | name 非法字符 | 双节点 | name="it_p0_shm_inv@lid!" | `UBS_ERR_INVALID_ARG` |
| P0-ShmCreate-InvalidVal-01 | size < 4MB | 双节点 | size=1MB | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-ShmCreate-Dup-01 | 同名重复 | 双节点 | region={slot_id_1,slot_id_2}, provider=NULL; 同名再调一次 | `UBS_ENGINE_ERR_EXISTED` |
| P0-ShmCreate-InvalidVal-02 | size > 256GB | 双节点 | size=257GB; 超过 `UBS_MEM_MAX_MEMID_NUM * 128MB` | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-ShmCreate-NullPtr-01 | 空指针 | 双节点 | name=NULL | `UBS_ERR_NULL_POINTER` |
| P0-ShmCreate-BoundMin-01 | size=4MB | 双节点 | region={slot_id_1,slot_id_2}, provider=NULL, size=4MB; `mem_stage∈{CREATING,EXIST}`, `mem_size==4MB`, `unit_size>0` | `UBS_SUCCESS` |
| P0-ShmCreate-BoundMax-01 | name=64字节 | 双节点 | name=64 字节, region={slot_id_1,slot_id_2}, provider=NULL, size=128MB; `mem_stage∈{CREATING,EXIST}`, `name==输入`, `mem_size==128MB`, `unit_size>0` | `UBS_SUCCESS` |

#### ubs_mem_shm_create_with_affinity

```
int32_t ubs_mem_shm_create_with_affinity(const char* name, uint64_t size, uint32_t affinity_socket_id,
                                         uint8_t usr_info[32], uint64_t flag, const ubs_mem_nodes_t* region,
                                         const ubs_mem_nodes_t* provider)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，最大长度64字节（不含结尾字符`\0`） |
| 入参 | `size` | 借用大小，单位Byte，≥ 4MB |
| 入参 | `affinity_socket_id` | 亲和的cpu socket_id |
| 入参 | `usr_info` | 调用方私有数据，32字节 |
| 入参 | `flag` | 额外的内存借用属性 |
| 入参 | `region` | `ubs_mem_nodes_t*`，使用共享内存的节点范围，NULL表示全量节点 |
| 入参 | `provider` | `ubs_mem_nodes_t*`，资源提供方节点范围，NULL表示不指定 |

**ubs_mem_nodes_t**:

| 字段 | 类型 | 说明 |
|------|------|------|
| `node_cnt` | `uint32_t` | 实际有效的节点数量，取值范围[1-16] |
| `slot_ids[16]` | `uint32_t[16]` | 节点ID数组，实际有效长度为 node_cnt |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmCreateAffinity-Ok-01 | 标准创建 | 双节点 | 从拓扑获取请求节点的合法 socket_id 作为 affinity_socket_id; region={1,2}, provider=NULL, size=128MB; `UBS_mem_stage∈{CREATING,EXIST}SUCCESS`，`mem_size==128MB`，`unit_size>0`，`name==输入`，`export_node.slot_id>0`，`export_node.slot_id∈region` | `UBS_SUCCESS` |
| P0-ShmCreateAffinity-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-ShmCreateAffinity-InvalidVal-01 | size < 4MB | 双节点 | size=1MB | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-ShmCreateAffinity-NullPtr-01 | 空指针 | 双节点 | name=NULL | `UBS_ERR_NULL_POINTER` |
| P0-ShmCreateAffinity-BadParam-01 | 不存在的 socket_id | 双节点 | affinity_socket_id=9999 | `UBS_ENGINE_ERR_SHM_AFFINITY_PARAMS_ABNORMAL` |
| P0-ShmCreateAffinity-Dup-01 | 同名重复 | 双节点 | 同名再调一次 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_shm_create_with_lender

```
int32_t ubs_mem_shm_create_with_lender(const char* name, uint8_t usr_info[UBS_MEM_MAX_USR_INFO_LEN], uint64_t flag,
                                       const ubs_mem_nodes_t* region, const ubs_mem_lender_t* lender)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，最大长度64字节（不含结尾字符`\0`） |
| 入参 | `usr_info` | 调用方私有数据，32字节 |
| 入参 | `flag` | 额外的内存借用属性 |
| 入参 | `region` | `ubs_mem_nodes_t*`，使用共享内存的节点范围，NULL表示全量节点 |
| 入参 | `lender` | `ubs_mem_lender_t*`，借出方描述，字段见下表 |

**`ubs_mem_lender_t` 字段说明**

| 字段 | 类型 | 说明 |
|------|------|------|
| `lender_size` | `uint64_t` | 借出内存大小，≥ 4MB |
| `slot_id` | `uint32_t` | 借出节点 slot_id |
| `socket_id` | `uint32_t` | 借出节点 socket_id，通过 TopoLinkList 获取 peer_socket_id |
| `numa_id` | `uint32_t` | 借出节点 numa_id，通过 TopoNodeList 匹配 socket 后取 numa_ids |
| `port_id` | `uint32_t` | 借出链路 port_id，通过 TopoLinkList 获取 peer_port_id |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmCreateLender-Ok-01 | 指定借出节点 | 双/四节点 | 入参: usr_info=0, flag=0, region={双:1,2 / 四:1,2,3,4}, lender={slot_id=节点2, socket_id/numa_id/port_id由topo获取, lender_size=128MB}; 出参(MemShmGet): `mem_stage∈{CREATING,EXIST}`, `mem_size==128MB`, `unit_size>0`, `name==输入`, `export_node.slot_id==lender.slot_id`, `export_node.slot_id>0` | `UBS_SUCCESS` |
| P0-ShmCreateLender-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-ShmCreateLender-InvalidVal-01 | lender_size < 4MB | 双节点 | lender.lender_size=1 | `UBS_ENGINE_ERR_OUT_OF_RANGE` |
| P0-ShmCreateLender-NullPtr-01 | name=NULL | 双节点 | name=NULL | `UBS_ERR_NULL_POINTER` |
| P0-ShmCreateLender-BadParam-01 | 不存在的 slot_id | 双节点 | lender.slot_id=999 | `UBS_ENGINE_ERR_ALLOCATE` |
| P0-ShmCreateLender-Dup-01 | 同名重复 | 双节点 | 同名再调 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_shm_attach

```
int32_t ubs_mem_shm_attach(const char* name, const ubs_mem_fd_owner_t* owner, mode_t mode,
                           ubs_mem_shm_desc_t** shm_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 入参 | `owner` | `ubs_mem_fd_owner_t*`，属主进程信息，可为 NULL |
| 入参 | `mode` | 权限 mode |
| 出参 | `shm_desc` | `ubs_mem_shm_desc_t**`，调用方需 free 释放 |

**ubs_mem_shm_import_desc_t** (每个 attach 节点一条):

| 字段 | 类型 | 说明 |
|------|------|------|
| `memid_cnt` | `uint32_t` | 内存块数量，== ceil(mem_size / unit_size) |
| `memids[2048]` | `uint64_t[2048]` | 内存块标识 |
| `import_node` | `ubs_topo_node_t` | 借入节点 |
| `mem_stage` | `ubs_mem_stage` | 内存状态 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmAttach-Ok-01 | attach 后校验内存块数 | 双节点 | 入参: owner=NULL, mode=0; 先 create(256MB, region={1,2}) + attach; 出参: `mem_stage∈{CREATING,EXIST}`, `mem_size==256MB`, `unit_size>0`, `import_desc_cnt>=1`, `import_desc[0].memid_cnt==ceil(256MB/unit_size)`, `import_desc[0].memid_cnt>0`, `import_desc[0].import_node.slot_id>0` | `UBS_SUCCESS` |
| P0-ShmAttach-NotReady-01 | 未创建时 attach | 双节点 | name 不存在 | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-ShmAttach-Dup-01 | 重复 attach | 双节点 | 已 attach 再调 | `UBS_ENGINE_ERR_EXISTED` |

#### ubs_mem_shm_get

```
int32_t ubs_mem_shm_get(const char* name, ubs_mem_shm_desc_t** shm_desc)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识 |
| 出参 | `shm_desc` | `ubs_mem_shm_desc_t**`，字段同上 `shm_create` 出参 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmGet-NotExist-01 | 查询不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-ShmGet-NullPtr-01 | 空指针 | 双节点 | shm_desc=NULL | `UBSE_ERR_NOT_EXIST` |
| P0-ShmGet-OverLen-01 | name超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_shm_list / ubs_mem_shm_list_with_prefix

```
int32_t ubs_mem_shm_list(ubs_mem_shm_desc_t** shm_descs, uint32_t* shm_desc_cnt)
int32_t ubs_mem_shm_list_with_prefix(const char* name_prefix, ubs_mem_shm_desc_t** shm_descs, uint32_t* shm_desc_cnt)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name_prefix` | 借用标识前缀（仅 list_with_prefix） |
| 出参 | `shm_descs` | `ubs_mem_shm_desc_t**`，调用方需 free 释放 |
| 出参 | `shm_desc_cnt` | `uint32_t*`，返回条数 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmList-Ok-01 | list + 前缀过滤 | 双节点 | 创建 2 个 SHM (prefix `aaa_`/`bbb_`, 128MB/256MB, region={1,2}); `ubs_mem_shm_list`: 逐条校验 `mem_stage∈{CREATING,EXIST}`, `mem_size>0`, `unit_size>0`, `export_node.slot_id>0`, `export_node.slot_id∈region`, 验证两个 name 都在列表且 `mem_size` 一致; `ubs_mem_shm_list_with_prefix("aaa_")` 返回 1 条且 name 以 `aaa_` 开头, `list_with_prefix("zzz_")` 返回 0 条 | `UBS_SUCCESS` |
| P0-ShmList-NullPtr-01 | 空指针 | 双节点 | `ubs_mem_shm_list`: descs=NULL 或 shm_cnt=NULL; `ubs_mem_shm_list_with_prefix`: descs=NULL 或 shm_cnt=NULL | `UBS_ERR_NULL_POINTER` |
| P0-ShmList-OverLen-01 | prefix超长 | 双节点 | `ubs_mem_shm_list_with_prefix`: name_prefix ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_shm_detach

```
int32_t ubs_mem_shm_detach(const char* name)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmDetach-Ok-01 | attach 后 detach | 双节点 | 先 create(128MB, region={1,2}) + attach + detach; detach 返回成功后再 MemShmGet 验证 import_desc_cnt 变化 | `UBS_SUCCESS` |
| P0-ShmDetach-NotReady-01 | 未 attach 时 detach | 双节点 | 未 attach 的 name | `UBS_ENGINE_ERR_SHM_NO_ATTACH` |

#### ubs_mem_shm_delete

```
int32_t ubs_mem_shm_delete(const char* name)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `name` | 借用标识，长度 ≤ 64 |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmDel-Ok-01 | 创建后删除 | 双节点 | 先 create(128MB, region={1,2}); delete 后 MemShmGet 验证已不存在 | `UBS_SUCCESS` |
| P0-ShmDel-NotExist-01 | 删除不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-ShmDel-Dup-01 | 重复删除 | 双节点 | 同名再删 | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-ShmDel-OverLen-01 | name超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |

#### ubs_mem_shm_fault_register

```
int32_t ubs_mem_shm_fault_register(ubs_mem_shm_fault_handler handler)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `handler` | 故障回调函数指针，类型 `int32_t (*)(const char* name, uint64_t memid, ubs_mem_fault_type_t type)`，可为 NULL |
| 返回 | `int32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmFaultReg-NullPtr-01 | NULL handler | 单节点 | handler=NULL | `UBS_ERR_NULL_POINTER` |

#### ubs_mem_shm_get_memid_by_import

```
int32_t ubs_mem_shm_get_memid_by_import(const char* name, uint64_t import_memid, ubs_mem_export_memid_t* mem_info)
```

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ShmMemidByImport-Ok-01 | 正常查询 | 双节点 | 创建(128MB, region={1,2})+attach, 用 import_desc[0].memids[0] 作为 import_memid 查询; 出参: `export_slot_id>0`, `export_memid>0` | `UBS_SUCCESS` |
| P0-ShmMemidByImport-NotExist-01 | name 不存在 | 双节点 | 不存在的 name | `UBS_ENGINE_ERR_NOT_EXIST` |
| P0-ShmMemidByImport-OverLen-01 | name 超长 | 双节点 | name ≥ 65 | `UBS_ERR_INVALID_ARG` |
| P0-ShmMemidByImport-NotExistMemId-01 | attach后不存在的memId | 双节点 | 创建+attach后用不存在的 import_memid 查询 | `UBS_ENGINE_ERR_NOT_EXIST` |

---

### 2.6 URMA QoS

#### ubs_urma_qos_create

```
uint32_t ubs_urma_qos_create(const ubs_urma_qos_config_t* configs, uint32_t count)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `configs` | `ubs_urma_qos_config_t[]`，priority∈{0,1}，bandwidth>0 (Gbps) |
| 入参 | `count` | 配置数量，1~2 |
| 返回 | `uint32_t` | 错误码 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-UrmaQosCreate-Ok-01 | 创建单优先级 | 单节点 | count=1; priority=0; bandwidth=100 | `UBS_SUCCESS` |

#### ubs_urma_qos_get

```
uint32_t ubs_urma_qos_get(ubs_urma_qos_config_t** configs, uint32_t* count)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 出参 | `configs` | `ubs_urma_qos_config_t[]`，接口内 malloc |
| 出参 | `count` | `uint32_t*`，配置数量 |

（P0 级用例仅空指针校验，创建→查询一致性属 P1）

#### ubs_urma_qos_delete

```
uint32_t ubs_urma_qos_delete(void)
```

（无 P0 用例，删除前置条件校验属 P1）

---

### 2.7 NPU

#### ubs_npu_device_list_query

```
int32_t ubs_npu_device_list_query(ubs_npu_device_info_t** device_list, uint32_t* count)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 出参 | `device_list` | `ubs_npu_device_info_t[]` |
| 出参 | `count` | `uint32_t*` |

#### ubs_npu_device_alloc

```
int32_t ubs_npu_device_alloc(const char* device_name, ubs_npu_device_info_t* dev_info)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `device_name` | 设备名 |
| 出参 | `dev_info` | `ubs_npu_device_info_t*` |

#### ubs_npu_device_free

```
int32_t ubs_npu_device_free(const char* device_name)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `device_name` | 要释放的设备名 |
| 返回 | `int32_t` | 错误码 |

#### ubs_uba_tid_size_query

```
int32_t ubs_uba_tid_size_query(uint32_t* tid_size)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 出参 | `tid_size` | `uint32_t*` |

NPU 用例由 `zhisuan_npu_single_node` 承载，未按编号命名：

| 用例名 | 场景 | 被验证接口 | 入参/出参校验 |
|--------|------|-----------|--------------|
| `DeviceListQuery` | NPU 单节点 | `ubs_npu_device_list_query` | `*count>0`; 设备字段非空 |
| `DeviceAllocFreeLifecycle` | NPU 单节点 | `ubs_npu_device_alloc` + `ubs_npu_device_free` | 分配→释放→再分配，完整生命周期间无泄漏 |
| `UbaTidSizeQueryAfterAlloc` | NPU 单节点 | `ubs_uba_tid_size_query` | 分配后 `*tid_size` 与预期一致 |
| `RepeatAllocAndFree` | NPU 单节点 | `ubs_npu_device_alloc` + `ubs_npu_device_free` | 反复分配释放不崩溃 |
| `RepeatDealloc` | NPU 单节点 | `ubs_npu_device_free` | 重复释放正确处理 |
| `PreemptDevice` | NPU 单节点 | `ubs_npu_device_alloc` | 抢占已分配设备正确处理 |
| `ConcurrentSuccess` | NPU 单节点 | `ubs_npu_device_alloc` + `ubs_npu_device_free` | 并发调用最终一致 |

---

### 2.8 Error

#### ubs_error_name / ubs_error_string

```
const char* ubs_error_name(int32_t error)
const char* ubs_error_string(int32_t error)
```

| 类型 | 参数 | 说明 |
|------|------|------|
| 入参 | `error` | 错误码 |
| 返回 | `const char*` | 错误码的名称/描述字符串 |

| 编号 | 用例名 | 场景 | 入参/出参校验 | 预期 |
|------|--------|------|--------------|------|
| P0-ErrName-Ok-01 | 已知错误码 | 单节点 | error_code=0 | 返回 `"UBS_SUCCESS"` |
| P0-ErrName-BadParam-01 | 未知错误码 | 单节点 | 非法 error_code | 返回非空字符串，不崩溃 |

---

## 三、CLI 命令 P0 用例

### 3.1 Topo

#### display node

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--node` | 节点 ID，范围 1~255，默认本节点 |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| node | `hostname(slotId)` | 主机名(槽位号) |
| role | `master` / `standby` / `agent` | 节点角色 |
| bonding-eid | `HHHH:HHHH:...` | Bonding EID |
| guid | `CC08-A000-...` | 节点全局唯一标识符 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliNode-Ok-01 | 默认查询本节点 | 单节点 | 无参数; `node`(hostname(slotId))非空; `slot_id` 与集群 GetSpec 一致; `role`∈{`master`,`standby`,`agent`}; `bonding-eid` 非空; `guid` 非空 | 成功 |
| P0-CliNode-Ok-02 | 指定有效节点查询 | 双节点 | `-n 2`; `node` 包含 `(2)`; `slot_id` 与集群 GetSpec 一致; `role` 有效; `bonding-eid` 非空; `guid` 非空 | 成功 |
| P0-CliNode-BadParam-01 | 不存在的 nodeId | 单节点 | `-n 9`（1~255 内但不存在的节点） | 报错 |
| P0-CliNode-BadParam-02 | nodeId 超范围/非法 | 单节点 | `-n 0` / `-n 256` / `-n abc` | 报错 |

#### display cluster

无选项。

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| node | `hostname(slotId)` | 主机名(槽位号) |
| role | `master` / `standby` / `agent` | 节点角色 |
| bonding-eid | `HHHH:HHHH:...` | Bonding EID |
| guid | `CC08-A000-...` | 节点全局唯一标识符 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliCluster-Ok-01 | 查询集群信息 | 双/四节点 | 无参数; 1 个 `master`+1 个 `standby`+其余 `agent`、每行 `bonding-eid` 非空、`guid` 与 LCNE 一致; 各节点 `slotId` 不一致 | 成功 |

#### display topo -t cpu

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 拓扑类型，必选，当前仅支持 `cpu` |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| link-id | `node/socket/port-node/socket/port` | 链路 ID（不可用时显示 `-`） |
| node | `hostname(slotId)` | 本端节点（不可用时显示 `-`） |
| socket | 整数 | 本端 CPU socketId（不可用时显示 `-`） |
| port | 整数 | 本端 CPU 硬件端口（不可用时显示 `-`） |
| interface-name | `400GUB1/1/1` | 本端接口名（不可用时显示 `-`） |
| peer-node | `hostname(slotId)` | 对端节点（不可用时显示 `-`） |
| peer-socket | 整数 | 对端 CPU socketId（不可用时显示 `-`） |
| peer-port | 整数 | 对端 CPU 硬件端口（不可用时显示 `-`） |
| peer-interface-name | `400GUB1/1/1` | 对端接口名（不可用时显示 `-`） |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliTopoCpu-Ok-01 | CPU 拓扑一致性 | 四节点 | ① 从 LCNE 获取拓扑连接列表; ② 从 CLI 执行 `display topo -t cpu` 获取链路列表; ③ 生成对比 key：`localSlot-localSocketId-localPort -> remoteSlot-remoteSocketId-remotePort`; ④ 过滤 CLI 中 linkId 为空或"-"的无效链路; ⑤ 对比 LCNE 与 CLI 的 key 集合，不应存在仅在 LCNE 中或仅在 CLI 中的链路 | 成功 |

### 3.2 Mem

#### check memory

无选项。

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| node | `hostname(slotId)` | 主机名(槽位号)，不可用时显示 `-(slotId)` |
| status | `ok` / `nok` | 内存健康状态 |
| detail | `cluster state: ok; obmm: ok; sysSentry: ok` | 各组件状态：cluster state / obmm / sysSentry |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliCheckMem-Ok-01 | 内存健康检查 | 双节点 | ① 无参数; ② 输出包含表头 `node`、`status`、`detail`; ③ 输出包含节点 1 和节点 2 的信息; ④ detail 字段包含 `cluster state`、`obmm`、`sysSentry`; ⑤ 输出不包含 `ERROR` 或 `Failed` 错误信息 | 成功 |

#### display memory -t config

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 必选，取值: `config` |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| node | `hostname(slotId)` | 主机名(槽位号) |
| isLender | `true` / `false` | 是否可作为内存借出方 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliMemConfig-Ok-01 | 查询内存配置 | 双节点 | ① 无参数; ② 返回配置列表不为空; ③ 每条配置的 `node` 字段非空; ④ 每条配置的 `isLender` 字段为 "true" | 成功 |

#### display memory -t numa_status

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 必选，取值: `numa_status` |
| `-a` | `--all` | 显示全部 hugepage 类型（flag） |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| node | `hostname(slotId)` | 主机名(槽位号) |
| numa | 整数 | NUMA ID |
| total | 整数 | NUMA 内存总量，单位 MB |
| used | 整数 | NUMA 已用内存，单位 MB |
| free | 整数 | NUMA 空闲内存，单位 MB |
| used_percent | 浮点数 | 内存使用比例，保留一位小数 |
| 2M_total | 整数 | 2M 大页总数（`-a` 时显示，4k 页环境） |
| 2M_free | 整数 | 2M 大页空闲数 |
| 1G_total | 整数 | 1G 大页总数（`-a` 时显示，4k 页环境） |
| 1G_free | 整数 | 1G 大页空闲数 |
| 512M_total | 整数 | 512M 大页总数（`-a` 时显示，64k 页环境） |
| 512M_free | 整数 | 512M 大页空闲数 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliNumaStatus-Ok-01 | NUMA 状态 | 双节点 | ① 不带 `-a` 查询，验证输出包含表头 `node`、`numa`、`total`、`used`、`free`、`used_percent`，不包含 `ERROR`; ② 带 `-a` 查询，验证输出包含上述表头以及 `2M`、`1G` 大页信息，不包含 `ERROR` | 成功 |

#### display memory -t borrow_detail

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 必选，取值: `borrow_detail` |
| `-bt` | `--borrow-type` | 借用类型过滤，取值: `fd` / `numa` / `share` / `addr` |
| `-n` | `--name` | 按名称过滤 |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| name | 字符串 | 借用名称 |
| type | `fd` / `numa` / `share` / `addr` | 借用类型 |
| borrow_node | `hostname(slotId)` | 借入节点 |
| lend_node | `hostname(slotId)` | 借出节点 |
| lend_numa | `numaId(socketId)` | 借出 NUMA |
| lend_size | 整数 | 借出大小，单位字节 |
| status | `creating` / `exist` / `fault` / `single` | 状态 |
| handle | 整数 / `-` | 句柄，无则为 `-` |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliBorrowDetail-Ok-01 | 内存类型过滤查询 | 双节点 | ① 创建 NUMA/FD/SHARE 三种类型内存; ② 不过滤时查询，验证返回所有借用记录; ③ 按 type 过滤查询（numa/fd/share），验证每种类型返回正确记录且 lendSize 包含 "128"; ④ 按 name 过滤查询，验证返回指定记录; ⑤ type + name 组合过滤，验证返回匹配记录; ⑥ 清理所有内存后查询，验证账本为空 | 成功 |

#### display memory -t node_borrow

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 必选，取值: `node_borrow` |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| borrow_node | `hostname(slotId)` | 借入节点 |
| lend_node | `hostname(slotId)` | 借出节点 |
| size | 字符串 | 借入大小 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliNodeBorrow-Ok-01 | 查询节点借入汇总 | 双节点 | ① 创建 NUMA 内存（128M），查询 node_borrow，记录 size; ② 创建 FD 内存（128M），查询 node_borrow，验证新增一条记录; ③ 创建 SHARE 内存（128M），查询 node_borrow，验证记录数量不变（share 不记录）; ④ 清理所有内存; ⑤ 清理后查询 node_borrow，验证结果为空 | 成功 |

#### display memory -t node_lend

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 必选，取值: `node_lend` |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| lend_node | `hostname(slotId)` | 借出节点 |
| borrow_node | `hostname(slotId)` | 借入节点 |
| size | 字符串 | 借出大小 |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliNodeLend-Ok-01 | 查询节点借出汇总 | 双节点 | ① 创建 NUMA 内存（128M），查询 node_lend，记录 size; ② 创建 FD 内存（128M），查询 node_lend，验证新增一条记录; ③ 创建 SHARE 内存（128M），查询 node_lend，验证记录数量不变（share 不记录）; ④ 清理所有内存; ⑤ 清理后查询 node_lend，验证结果为空 | 成功 |

#### create memory

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-t` | `--type` | 创建类型，必选，取值: `numa` / `fd` / `share` |
| `-n` | `--name` | 唯一名称，≤64 字符，仅含字母/数字/`.`/`:`/`-`/`_` |
| `-s` | `--size` | 借用大小，≥4M（如 `128M`、`1G`） |
| `-l` | `--link-id` | 链路 ID，格式 `nodeID/socketID/portID-nodeID/socketID/portID`，仅 `numa` 时有效 |
| `-r` | `--region` | 共享 region 节点，格式 `node1,node2`（如 `1,2`），仅 `share` 时有效 |

**回显：** 失败输出错误信息。成功回显因类型而异：

| 类型 | 回显字段 |
|------|----------|
| NUMA | `name`, `size`, `numa-id`, `import-node`, `export-node` |
| FD | `name`, `size`, `mem-ids`, `import-node`, `export-node` |
| SHARE | `name`, `size`, `export-node`, `region` |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliCreateNuma-Ok-01 | 创建 numa | 双节点 | `-t numa -n <name> -s 128M`; ① `name` == 传入值; ② `size` == "128MB"; ③ `numa-id >= 0`; ④ `import-node` == 本节点ID; ⑤ `export-node` 非本节点ID; ⑥ `display borrow_detail` 可查 | 回显字段完整且正确 |
| P0-CliCreateNuma-LinkId-Ok-01 | 指定链路创建numa | 四节点 | `-t numa -n <name> -s 128M -l <linkId>`; ① `name` == 传入值; ② `size` == "128MB"; ③ `numa-id >= 0`; ④ `import-node` == 本节点ID; ⑤ `export-node` == 链路peer节点ID; ⑥ `borrow_detail` 校验 `borrowNode` == 本节点, `lendNode` == 链路peer节点 | 回显字段完整且精确匹配 |
| P0-CliCreateNuma-InvalidChar-01 | 非法 name | 双节点 | `-t numa -n "inv@lid_n@me!" -s 128M` 非法字符 | 报错 |
| P0-CliCreateNuma-Dup-01 | 重复创建 | 双节点 | 同名 `-t numa` 再调一次 | 报错 EXISTED |
| P0-CliCreateFd-Ok-01 | 创建 fd | 双节点 | `-t fd -n <name> -s 128M`; ① `name` == 传入值; ② `size` == "128MB"; ③ `mem-ids` 非空; ④ `import-node` 为本节点ID; ⑤ `export-node` 非本节点ID; ⑥ `display borrow_detail -bt fd` 可查 | 回显字段完整且正确 |
| P0-CliCreateFd-InvalidVal-01 | size=0 | 双节点 | `-t fd -n <name> -s 0` | 报错 |
| P0-CliCreateShare-Ok-01 | 创建 share | 四节点 | `-t share -n <name> -s 128M -r 1,2,3,4`; ① `name` == 传入值; ② `size` == "128MB"; ③ `export-node` 非空; ④ `region` == 传入值; ⑤ `display borrow_detail -bt share` 可查 | 回显字段完整且正确 |
| P0-CliCreateShare-OverLen-01 | name 超长 | 单节点 | `-t share -n <65字符> -s 128M` | 报错 |
| P0-CliCreateShare-NameLen64-Ok-01 | name边界64 | 单节点 | `-t share -n <64字符> -s 4M -r 1`; ① `name` == 传入值; ② `size` == "4MB"; ③ `export-node` 非空; ④ `region` == "1"; ⑤ 清理后删除 | 创建成功 |

#### delete memory

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--name` | 唯一名称 |
| `-t` | `--type` | 删除类型，取值: `numa`(默认) / `fd` / `share` / `addr` |

**回显：** 成功输出 `Delete successfully`，失败输出错误信息。

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliDelMem-Ok-01 | 创建后删除 | 双节点 | 创建 numa/fd/share 各一个; `-t numa/fd/share -n <name>` 删除; `display borrow_detail` 验证均查不到 | `Delete successfully` |
| P0-CliDelMem-NotExist-01 | 删除不存在 | 单节点 | `-t numa -n not_exist` / `-t fd -n not_exist` / `-t share -n not_exist` | 报错 |
| P0-CliDelMem-Dup-01 | 重复删除 | 双节点 | 创建 numa/fd/share 各一个，删除两次，第二次验证报错 | 报错 |
| P0-CliDelMem-OverLen-01 | name超长 | 单节点 | `-t numa -n <65字符>` | 报错 |
| P0-CliDelAddr-NotExist-01 | 删除addr不存在 | 单节点 | `-t addr -n not_exist` | 报错 |

#### attach memory

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--name` | 唯一名称，长度 1~64 |

**回显：** 成功输出 `name`/`size`/`mem-ids`/`import-node`/`export-node`/`region` 信息，失败输出错误信息。

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliAttachMem-Ok-01 | attach 成功 | 双节点 | 创建 share 后 attach; `name`/`size`/`mem-ids`/`import-node` 非空 | 成功 |
| P0-CliAttachMem-NotReady-01 | attach 不存在 | 双节点 | 不存在的 name | 报错 |
| P0-CliAttachMem-Dup-01 | attach 重复 | 双节点 | 创建 share 后 attach 两次，第二次应失败 | 报错 |
| P0-CliAttachMem-OverLen-01 | name超长 | 单节点 | `-n <65字符>` | 报错 |

#### detach memory

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--name` | 唯一名称，长度 1~64 |

**回显：** 成功输出 `Detach successfully`，失败输出错误信息。

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliDetachMem-Ok-01 | detach 成功 | 双节点 | 创建 share → attach → detach | 成功 |
| P0-CliDetachMem-NotReady-01 | detach 未 attach | 单节点 | 未 attach | 报错 |
| P0-CliDetachMem-OverLen-01 | name超长 | 单节点 | `-n <65字符>` | 报错 |

### 3.3 URMA QoS

#### create urma-qos

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-p`/`--pri` | 优先级，必选，取值: `0` / `1`，支持逗号分隔（如 `0,1`） |
| `-c`/`--cir` | 承诺信息速率（带宽），必选，单位 Gbps，非负整数，支持逗号分隔 |
| `-n`/`--node` | 节点 ID（CLOS 组网不支持） |

**回显：** 成功输出 `create successfully`，失败输出错误信息。

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliCreateQos-Ok-01 | 创建单优先级 | 单节点 | `--pri 0 --cir 100` 正常参数 | create successfully |
| P0-CliCreateQos-BadParam-01 | 缺少参数 | 单节点 | 无参数 | 报错 |
| P0-CliCreateQos-BadParam-02 | 参数数量不匹配 | 单节点 | `--pri 0,1 --cir 100` pri 2个 cir 1个 | 报错 |
| P0-CliCreateQos-InvalidVal-01 | 无效 priority | 单节点 | `--pri 5 --cir 100` priority ∉ {0,1} | 报错 |
| P0-CliCreateQos-Dup-01 | 重复 priority | 单节点 | 再调一次，已存在同名 | 报错 |
| P0-CliCreateQos-OverCnt-01 | count 超上限 | 单节点 | count > 2 | 报错 |

#### display urma-qos

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--node` | 节点 ID（CLOS 组网不支持） |

**回显字段：**

| 字段 | 格式 | 说明 |
|------|------|------|
| priority | `0` / `1` | 优先级级别 |
| bandwidth(Gbps) | 整数 | 分配的带宽值，单位 Gbps |

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliDisplayQos-Ok-01 | 未创建时查询 | 单节点 | 无配置; 输出含 "No ETS QoS priority groups" | 成功 |

#### delete urma-qos

| 选项 | 长选项 | 说明 |
|------|--------|------|
| `-n` | `--node` | 节点 ID（CLOS 组网不支持） |

**回显：** 成功输出 `delete successfully`，失败输出错误信息。

| 编号 | 用例名 | 场景 | 入参/校验点 | 预期 |
|------|--------|------|------------|------|
| P0-CliDelQos-NotReady-01 | 未创建时删除 | 单节点 | 无配置; 幂等返回成功 | 成功 |

---

## 四、统计

### 按模块

| 模块 | SDK P0 | CLI P0 | 合计 |
|------|--------|--------|------|
| Client | 5 | — | 5 |
| Topo | 8 | 6 | 14 |
| Mem FD | 39 | — | 39 |
| Mem NUMA | 38 | — | 38 |
| Mem SHM | 43 | 27 | 70 |
| URMA QoS | 1 | 8 | 9 |
| NPU | 7 | — | 7 |
| Error | 2 | — | 2 |
| **合计** | **143** | **41** | **184** |



### 按场景

| 场景 | SDK P0 | CLI P0 | 合计 |
|------|--------|--------|------|
| 单节点 | 19 | 19 | 38 |
| 双节点 | 117 | 19 | 136 |
| 四节点 | 16 | 4 | 20 |
| NPU 单节点 | 7 | — | 7 |
| **合计** | **159** | **42** | **201** |
