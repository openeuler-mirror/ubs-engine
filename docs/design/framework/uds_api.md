# UBSE IPC 序列化与反序列化规则

## 1. UDS 基本信息

### 1.1 UDS 文件路径

- **默认路径**：`/var/run/ubse/ubse.sock`

### 1.2 使用方式

不涉及

### 1.3 权限要求

- **文件权限**：UDS 文件需要有读写权限，通常设置为 `0660`
- **用户权限**：客户端进程需要有访问 UDS 文件的权限，通常需要属于特定的用户组（如 `ubse` 组）
- **目录权限**：UDS 文件所在的目录（如 `/var/run/ubse/`）需要有执行权限，确保进程可以访问该目录

## 2. module_code 和 op_code 清单

### 2.1 模块码 (module_code)

| 模块码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_MEM | 0x0001 | UBSE内存基础模块 |
| UBSE_ELECTION | 0x0002 | 选举模块 |
| UBSE_NODE | 0x0003 | 节点模块 |
| UBSE_LONG_LINK_REGISTER | 0x0004 | 向服务端注册监听长连接事件 |
| UBSE_URMA | 0x0005 | URMA模块 |
| UBSE_NPU | 0x0006 | NPU模块 |
| UBSE_SSU | 0x0007 | SSU模块 |
| UBSE_VIP | 0x0008 | VIP框架模块，容器模式下经UDS注入配置 |

### 2.2 URMA 操作码 (op_code)

| 操作码 | 十六进制 | 说明 | 对应函数 |
|--------|----------|------|----------|
| UBSE_URMA_QOS_CREATE | 0x0001 | 创建URMA QoS | ubs_urma_qos_create |
| UBSE_URMA_QOS_DELETE | 0x0002 | 删除URMA QoS | ubs_urma_qos_delete |
| UBSE_URMA_CLI_QOS_GET | 0x0003 | CLI查询URMA QoS | - |
| UBSE_URMA_DEV_GET | 0x0004 | 获取URMA设备信息 | ubs_urma_dev_get |
| UBSE_URMA_DEV_ALLOC | 0x0005 | 分配URMA设备 | ubs_urma_dev_alloc |
| UBSE_URMA_DEV_FREE | 0x0006 | 释放URMA设备 | ubs_urma_dev_free |
| UBSE_URMA_CLI_DEV_GET | 0x0007 | CLI获取URMA设备信息 | - |
| UBSE_URMA_CLI_QOS_CREATE | 0x0008 | CLI创建URMA QoS | - |
| UBSE_URMA_CLI_QOS_DELETE | 0x0009 | CLI删除URMA QoS | - |
| UBSE_URMA_QOS_GET | 0x000A | 查询URMA QoS | ubs_urma_qos_get |

### 2.3 内存操作码 (op_code)

| 操作码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_MEM_FD_CREATE | 0x0001 | FD内存创建 |
| UBSE_MEM_FD_WITH_LEND_INFO | 0x0002 | 带出借方信息的FD创建 |
| UBSE_MEM_FD_CREATE_WITH_CANDIDATE | 0x0003 | 带候选节点的FD创建 |
| UBSE_MEM_FD_PERMISSION | 0x0004 | FD权限操作 |
| UBSE_MEM_FD_GET | 0x0005 | FD信息获取 |
| UBSE_MEM_FD_LIST | 0x0006 | FD列表查询 |
| UBSE_MEM_FD_DELETE | 0x0007 | FD删除/归还 |
| UBSE_MEM_FD_GET_MEM_ID_BY_IMPORT | 0x0008 | 按导入关系查询FD内存编号 |
| UBSE_MEM_NUMA_CREATE | 0x0010 | NUMA内存创建 |
| UBSE_MEM_NUMA_WITH_LEND_INFO | 0x0011 | 带出借方信息的NUMA创建 |
| UBSE_MEM_NUMA_CREATE_WITH_CANDIDATE | 0x0012 | 带候选节点的NUMA创建 |
| UBSE_MEM_NUMA_GET | 0x0013 | NUMA信息获取 |
| UBSE_MEM_NUMA_LIST | 0x0014 | NUMA列表查询 |
| UBSE_MEM_NUMA_DELETE | 0x0015 | NUMA删除/归还 |
| UBSE_MEM_NUMA_GET_MEM_ID_BY_IMPORT | 0x0016 | 按导入关系查询NUMA内存编号 |
| UBSE_MEM_SHM_CREATE | 0x0020 | 共享内存创建 |
| UBSE_MEM_SHM_ATTACH | 0x0021 | 共享内存附加 |
| UBSE_MEM_SHM_GET | 0x0022 | 共享内存信息获取 |
| UBSE_MEM_SHM_LIST | 0x0023 | 共享内存列表查询 |
| UBSE_MEM_SHM_DETACH | 0x0024 | 共享内存分离 |
| UBSE_MEM_SHM_DELETE | 0x0025 | 共享内存删除 |
| UBSE_MEM_SHM_MEMID_STATUS_GET | 0x0026 | 共享内存状态获取 |
| UBSE_MEM_SHM_CREATE_WITH_AFFINITY | 0x0027 | 带亲和的共享内存创建 |
| UBSE_MEM_SHM_LIST_WITH_PREFIX | 0x0028 | 带前缀的共享内存列表查询 |
| UBSE_MEM_SHM_CREATE_WITH_LENDER | 0x0029 | 带指定借出方的共享内存创建 |
| UBSE_MEM_SHM_GET_MEM_ID_BY_IMPORT | 0x002A | 按导入关系查询共享内存编号 |
| UBSE_MEM_CLI_NODE_BORROW | 0x0030 | CLI节点内存借用 |
| UBSE_MEM_CLI_NODE_LEND | 0x0031 | CLI节点内存出借 |
| UBSE_MEM_CLI_BORROW_DETAIL_DEBT_PARTIAL_FETCH | 0x0032 | CLI分段获取借用详情中的债务信息 |
| UBSE_MEM_CLI_CHECK_STATUS | 0x0033 | CLI检查内存状态 |
| UBSE_MEM_CLI_CONFIG | 0x0034 | CLI查询节点内存配置 |
| UBSE_MEM_CLI_NUMA_STATUS | 0x0035 | CLI查询NUMA内存状态 |
| UBSE_MEM_CLI_DELETE_MEMORY | 0x0037 | CLI删除内存 |
| UBSE_MEM_CLI_NUMA_STATE_QUERY | 0x0038 | CLI查询NUMA状态 |
| UBSE_MEM_CLI_NUMA_CREATE | 0x0039 | CLI创建NUMA内存 |
| UBSE_MEM_CLI_NUMA_INFO_GET_BY_NAME | 0x0040 | CLI按名称查询NUMA借用关系 |
| UBSE_MEM_CLI_FD_CREATE | 0x0041 | CLI创建FD内存 |
| UBSE_MEM_CLI_FD_INFO_GET_BY_NAME | 0x0042 | CLI按名称查询FD借用关系 |
| UBSE_MEM_CLI_SHM_CREATE | 0x0043 | CLI创建共享内存 |
| UBSE_MEM_CLI_SHM_INFO_GET_BY_NAME | 0x0044 | CLI按名称查询共享内存借用关系 |
| UBSE_MEM_CLI_SHM_ATTACH | 0x0045 | CLI附加共享内存 |
| UBSE_MEM_CLI_SHM_DETACH | 0x0046 | CLI分离共享内存 |
| UBSE_MEM_CLI_MEMORY_DELETE_BY_NAME_TYPE | 0x0047 | CLI按名称和类型删除内存（聚合接口） |
| UBSE_MEM_CLI_PID_SET_THRESHOLD | 0x0048 | CLI设置PID阈值 |
| UBSE_MEM_CLI_PRINT_PID_INFO | 0x0049 | CLI查询PID信息 |
| UBSE_MEM_CLI_PID_UNSET | 0x0050 | CLI删除PID配置 |

### 2.4 节点操作码 (op_code)

| 操作码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_NODE_LIST | 0x0001 | 节点列表 |
| UBSE_NODE_CPU_TOPO_LIST | 0x0002 | CPU拓扑列表 |
| UBSE_NODE_NUMA_MEM_GET | 0x0003 | NUMA内存获取 |
| UBSE_NODE_GET | 0x0004 | 节点信息获取 |
| UBSE_NODE_CLI_NODE_INFO | 0x0005 | CLI节点信息 |
| UBSE_NODE_CLI_CPU_TOPO_LIST | 0x0006 | CLI CPU拓扑列表 |
| UBSE_CLUSTER_INFO | 0x0007 | 集群信息 |
| UBSE_NODE_CLI_CLUSTER_INFO | 0x0008 | CLI集群信息 |

### 2.5 选举操作码 (op_code)

| 操作码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_ELECTION_QUERY_NODE_ID | 0x0001 | 查询节点ID |

### 2.6 NPU 操作码 (op_code)

| 操作码 | 十六进制 | 说明 | 对应函数 |
|--------|----------|------|----------|
| UBSE_NPU_TEST | 0x0001 | NPU测试 | - |
| UBSE_NPU_GET_HOST_DEVICES | 0x0002 | 查询Host侧NPU设备 | ubs_npu_device_list_query |
| UBSE_NPU_ALLOC_UB_DEVICES | 0x0003 | 分配UB设备 | ubs_npu_device_alloc |
| UBSE_NPU_FREE_UB_DEVICES | 0x0004 | 释放UB设备 | ubs_npu_device_free |
| UBSE_NPU_QUERY_UBA_TID_SIZE | 0x0005 | 查询UBA TID大小 | ubs_uba_tid_size_query |
| UBSE_NPU_QUERY_PRODUCT_TYPE | 0x0006 | 查询产品类型 | ubs_npu_product_type_query |

### 2.7 SSU 操作码 (op_code)

| 操作码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_IPC_SSU_LIST_ALLOC_INFO | 0x0004 | 查询分配信息列表 |
| UBSE_IPC_SSU_GET_ALLOC_INFO_BY_NAME | 0x0005 | 按名称查询分配信息 |
| UBSE_IPC_SSU_GET_NS_STATS | 0x0006 | 查询命名空间统计信息 |
| UBSE_IPC_SSU_GET_CONNECT_INFO | 0x0007 | 查询连接信息 |
| UBSE_IPC_SSU_ADD_ACCESS_PERMISSION | 0x0008 | 添加访问权限 |
| UBSE_IPC_SSU_REMOVE_ACCESS_PERMISSION | 0x0009 | 移除访问权限 |
| UBSE_IPC_SSU_ALLOC_SPACE | 0x000A | 分配存储空间 |
| UBSE_IPC_SSU_ATTACH_SPACE | 0x000B | 挂载存储空间 |
| UBSE_IPC_SSU_DETACH_SPACE | 0x000C | 卸载存储空间 |
| UBSE_IPC_SSU_FREE_SPACE | 0x000D | 释放存储空间 |
| UBSE_IPC_SSU_ATTACH_LINEAR_SPACE | 0x000E | 挂载线性编址空间 |
| UBSE_IPC_SSU_DETACH_LINEAR_SPACE | 0x000F | 卸载线性编址空间 |
| UBSE_IPC_SSU_ATTACH_STRIPED_SPACE | 0x0010 | 挂载条带化空间 |
| UBSE_IPC_SSU_DETACH_STRIPED_SPACE | 0x0011 | 卸载条带化空间 |
| UBSE_IPC_SSU_GET_FE_DEVICE_LIST | 0x0012 | 查询FE设备列表 |
| UBSE_IPC_SSU_FE_DEVICE_ALLOC | 0x0013 | 分配VFE设备 |
| UBSE_IPC_SSU_FE_DEVICE_FREE | 0x0014 | 释放VFE设备 |

### 2.8 VIP 操作码 (op_code)

| 操作码 | 十六进制 | 说明 |
|--------|----------|------|
| UBSE_VIP_CFG_PUSH | 0x0001 | 推送VIP配置 |

### 2.9 长连接事件操作码 (op_code)

模块码为 UBSE_LONG_LINK_REGISTER 时，客户端使用下列操作码向服务端登记需要监听的故障事件；故障发生时，服务端使用同一组操作码通过长连接向客户端推送通知。

| 操作码 | 十六进制 | 说明 | 对应函数 |
|--------|----------|------|----------|
| UBSE_LONGLINK_FAULT_SHM | 0x0001 | 共享内存故障通知 | ubs_mem_shm_fault_register |
| UBSE_LONGLINK_FAULT_FD | 0x0002 | FD内存故障通知 | ubs_mem_fd_fault_register |
| UBSE_LONGLINK_FAULT_NUMA | 0x0003 | NUMA内存故障通知 | ubs_mem_numa_fault_register |

## 3. 序列化规则 (SerializeRequestMessage)

### 3.1 总长度计算

```c++
const uint32_t totalLength = sizeof(bool) + sizeof(UbseRequestHeader) + requestMessage.header.bodyLen;
```

### 3.2 字段顺序与格式

| 字段 | 大小 | 类型 | 说明 |
|------|------|------|------|
| isResp | 1字节 | bool | 固定为false (0) |
| moduleCode | 2字节 | uint16_t | 模块代码，小端序 |
| opCode | 2字节 | uint16_t | 操作代码，小端序 |
| bodyLen | 4字节 | uint32_t | 请求体长度，小端序 |
| clientRequestId | 8字节 | uint64_t | 客户端请求ID，小端序 |
| body | bodyLen字节 | uint8_t[] | 请求体数据 |

### 3.3 序列化步骤

1. 计算总长度
2. 分配缓冲区
3. 写入isResp标志（值为false）
4. 写入请求头（UbseRequestHeader结构）
5. 写入请求体（如果bodyLen > 0）

### 3.4 错误处理

- 内存分配失败：返回UBSE_ERROR_SERIALIZE_FAILED
- 内存复制失败：返回UBSE_ERROR_SERIALIZE_FAILED

## 4. 反序列化规则 (Receive)

### 4.1 接收步骤

1. **接收isResp标志**：
   - 大小：1字节
   - 类型：bool
   - 说明：标识是否为响应消息（值为true）

2. **接收响应头**（UbseResponseHeader结构）：
   - 总大小：16字节
   - 字段：

     | 字段 | 大小 | 类型 | 说明 |
     |------|------|------|------|
     | statusCode | 4字节 | uint32_t | 操作状态码（0 = 成功，非0 = 错误码），小端序 |
     | bodyLen | 4字节 | uint32_t | 响应体长度，小端序 |
     | clientRequestId | 8字节 | uint64_t | 客户端请求ID，小端序 |

3. **接收响应体**：
   - 大小：bodyLen字节
   - 类型：uint8_t[]
   - 说明：仅当bodyLen > 0时接收

### 4.2 错误处理

- 接收isResp标志失败：返回UBSE_IPC_ERROR_RECV_FAILED
- 接收响应头失败：返回UBSE_IPC_ERROR_RECV_FAILED
- 响应体长度超过最大消息大小（10M）：返回UBSE_IPC_ERROR_RECV_FAILED
- 内存分配失败：返回UBSE_IPC_ERROR_RECV_FAILED
- 接收响应体失败：返回UBSE_IPC_ERROR_RECV_FAILED
- 超时：返回UBSE_ERR_TIMED_OUT

### 4.3 内存管理

- 响应体内存分配：使用new[]
- 响应体内存释放：使用delete[]
- 接收失败时需要释放已分配的内存

## 5. 数据结构定义

### 5.1 UbseRequestHeader

```c++
struct UbseRequestHeader {
    uint16_t moduleCode;      // 模块代码
    uint16_t opCode;          // 操作代码
    uint32_t bodyLen;         // 请求体长度
    uint64_t clientRequestId; // 客户端请求ID
};
```

### 5.2 UbseResponseHeader

```c++
struct UbseResponseHeader {
    uint32_t statusCode;      // 操作状态码（0 = 成功，非0 = 错误码）
    uint32_t bodyLen;         // 响应体长度
    uint64_t clientRequestId; // 客户端请求ID
};
```

## 6. 注意事项

- 所有字段使用小端序
- 所有字段连续存储，无填充
- 消息最大长度为10M（UBSE_MESSAGE_SIZE）
- 序列化和反序列化过程中需要处理内存分配和释放
- 接收过程中需要处理超时情况

## 7. 字符串解析规则 (unpackString)

### 7.1 字段顺序与格式

| 字段 | 大小 | 类型 | 说明 |
|------|------|------|------|
| strLen | 4字节 | uint32_t | 字符串长度，小端序 |
| str | strLen字节 | uint8_t[] | 字符串数据 |

### 7.2 解析步骤

1. 读取字符串长度（4字节）
2. 检查字符串长度是否合法（不超过最大长度，不超过剩余数据长度）
3. 读取字符串数据（strLen字节）
4. 移动数据指针到字符串结束位置

### 7.3 错误处理

- 数据长度不足：返回错误
- 字符串长度超过最大长度：返回错误
- 字符串长度超过剩余数据长度：返回错误

### 7.4 关键解析Response示例代码

```go
// unpackString unpacks a string from the response.
func unpackString(response []byte, maxLen uint32) (string, []byte, error) {
   if len(response) < 4 {
      return "", response, fmt.Errorf("invalid string length")
   }
   strLen := binary.LittleEndian.Uint32(response[0:])
   response = response[4:]

   if strLen > maxLen || int(strLen) > len(response) {
      return "", response, fmt.Errorf("invalid string length")
   }

   str := string(response[0:strLen])
   response = response[strLen:]

   return str, response, nil
}
```
