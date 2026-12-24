# ADSLite

[English](README.md) | 中文

ADSLite 是一个轻量级 ADS 通信库，提供统一 C API，并在运行时按环境自动选择后端：

- `standalone` 后端：使用项目内 `standalone/` 协议栈。
- `twincat` 后端：在 Windows 下通过 `TcAdsDll` 导入库调用 TwinCAT ADS API。

## 主要能力

- 统一 API：`AdsLiteAPI.h`
- 路由辅助：`AdsLiteInitRouting` / `AdsLiteInitRoutingEx` / `AdsLiteShutdownRouting`
- 同步读写：`AdsLiteSyncReadReq` / `AdsLiteSyncWriteReq` / `AdsLiteSyncReadWriteReq`
- 设备通知：`AdsLiteAddNotification` / `AdsLiteDelNotification`
- 变量按名/按句柄读写
- 系统服务启动进程：`AdsLiteStartProcess`（高级/隐藏能力）
- EtherCAT Master 枚举：`AdsLiteListECatMasters`
- 目标设备 HKLM 注册表按名读写：`AdsLiteRegReadValue` / `AdsLiteRegWriteValue`
- 运行时后端自动选择与强制覆盖

## 后端选择规则

- 环境变量 `ADSLITE_BACKEND`：`auto`(默认) / `standalone` / `twincat`
- `auto` 模式：
- Windows 下检测 `48898` 监听者为 `TCATSysSrv.exe` 且 TwinCAT 后端可用时，选择 `twincat`
- 否则选择 `standalone`
- 非 Windows：仅 `standalone`

## 构建

### 通用构建

```powershell
mkdir build
cd build
cmake ..
cmake --build .
```

### Windows + TcAdsDll 构建说明

项目当前使用仓库内固定相对路径查找 TwinCAT SDK 文件：

- 头文件：`TcAdsDll/Include/TcAdsAPI.h`
- 32 位导入库：`TcAdsDll/Lib/TcAdsDll.lib`
- 64 位导入库：`TcAdsDll/x64/lib/TcAdsDll.lib`

`CMakeLists.txt` 中的行为：

- 选项 `ADSLITE_ENABLE_TWINCAT` 默认 `ON`
- 若头文件和对应位数导入库都存在，编译宏 `ADSLITE_TWINCAT_ENABLED=1`
- 否则自动降级为 `ADSLITE_TWINCAT_ENABLED=0`（仅 standalone）

可用如下命令显式控制：

```powershell
cmake -S . -B build -DADSLITE_ENABLE_TWINCAT=ON
cmake --build build
```

## TcAdsDll 的安装与运行依赖

### 编译期检查

满足以下任一位数组合即可启用 TwinCAT 后端：

- x86: `TcAdsDll/Include/TcAdsAPI.h` + `TcAdsDll/Lib/TcAdsDll.lib`
- x64: `TcAdsDll/Include/TcAdsAPI.h` + `TcAdsDll/x64/lib/TcAdsDll.lib`

### 运行期检查

启用 TwinCAT 后端时，进程运行需要可加载 `TcAdsDll.dll`。

建议方式：

- 将匹配位数的 `TcAdsDll.dll` 放到可执行文件同目录
- 或将 DLL 所在目录加入 `PATH`
- 或确保 TwinCAT 安装目录在系统 DLL 搜索路径中

如果运行期找不到 DLL，Windows 会在加载时失败（即使编译和链接通过）。

## 使用者如何接入

### 1. 引入头文件

```cpp
#include "AdsLiteAPI.h"
#include "AdsLiteDef.h"
```

### 2. 初始化与通信

```cpp
uint16_t port = AdsLitePortOpen();
if (port == 0) {
    return -1;
}

AdsLiteSyncSetTimeout(port, 2000);

AmsNetId target{};
if (AdsLiteInitRouting("192.168.1.1", &target) != 0) {
    AdsLitePortClose(port);
    return -1;
}

AmsAddr addr{target, AMSPORT_R0_PLC_TC3};

int32_t value = 0;
uint32_t bytesRead = 0;
AdsLiteReadByName(port, &addr, "GVL.nCounter", &value, sizeof(value), &bytesRead);

AdsLitePortClose(port);
AdsLiteShutdownRouting(&target);
```

#### 路由初始化与 `AdsLiteInitRoutingEx`

`AdsLiteInitRouting` 行为保持不变：在 standalone 后端向目标注册回程路由时，仍固定使用默认 Windows 账户 `Administrator` / `1`；TwinCAT 后端仍只解析目标 NetId，路由由 TwinCAT 自身维护。

当目标设备的 Windows 账户不是上述默认账户时，可改用 `AdsLiteInitRoutingEx`，在 standalone 后端用调用方提供的用户名/密码完成回程路由注册：

```c
ADS_LITE_API int64_t AdsLiteInitRoutingEx(const char *addr, AmsNetId *ams,
                                          const char *username, const char *password);
```

行为要点：

- standalone：使用传入的 `username` / `password` 向目标发起 UDP 远程路由注册，再添加本地路由。
- 仅当对应参数为 `NULL` 时回退默认值（用户名 `Administrator`，密码 `1`）。空字符串 `""` 会原样发送到目标，不会替换为默认值。
- TwinCAT 后端忽略且不保存这两个参数，行为与 `AdsLiteInitRouting` 相同。
- 调用方无需区分当前选中的后端。若通过 `ADSLITE_BACKEND=twincat` 请求 TwinCAT，但运行时检测失败并回退到 standalone，则仍会使用传入 `AdsLiteInitRoutingEx` 的凭证。
- 凭证仅用于本次远程注册，不会在库内长期保存；密码不会写入日志。
- 远程注册失败（含账户错误）时，接口直接返回失败，不会继续添加本地路由。当前实现不会把远程注册失败当作“路由已存在”而跳过。

示例：

```cpp
uint16_t port = AdsLitePortOpen();
if (port == 0) {
    return -1;
}

AmsNetId target{};
// 目标 Windows 账户不是默认 Administrator/1 时使用 Ex
if (AdsLiteInitRoutingEx("192.168.1.1", &target, "MyUser", "MyPassword") != 0) {
    AdsLitePortClose(port);
    return -1;
}

// ... 读写通信 ...

AdsLiteShutdownRouting(&target);
AdsLitePortClose(port);
```

传输失败或重连失败（DNS 解析失败、TCP 连接失败，以及写长度不匹配后的重连）返回错误码，例如 `GLOBALERR_TARGET_PORT`、`GLOBALERR_NO_MEMORY`，不会向调用方抛出 C++ 异常。套接字已关闭或无效，或连接已被拆除时，读写返回错误码，而不是在 `sendto` 中崩溃。

### 2.1 广播发现设备（固定结构返回）

`AdsLiteDiscoverDevices` 会在给定超时窗口内收集所有响应设备，
返回固定结构字段（IP、NetId、名称、版本、systemId 等）。

接口原型：

```cpp
int64_t AdsLiteDiscoverDevices(const char *broadcastOrSubnet,
                               const AdsLiteDiscoveryOptions *pOptions,
                               AdsLiteDiscoveryDeviceInfo *pDevices,
                               uint32_t deviceCapacity,
                               uint32_t *pDeviceCount,
                               uint32_t *pBytesRequired);
```

参数说明：

- `broadcastOrSubnet`：广播地址或可解析主机名，推荐 `"255.255.255.255"`
- `pOptions`：可选，传 `nullptr` 时默认 `timeoutMs=2000`
- `pDevices`：输出数组，可为 `nullptr`（仅统计数量）
- `deviceCapacity`：`pDevices` 可写入的最大项数
- `pDeviceCount`：实际发现数量（必填）
- `pBytesRequired`：按实际发现数量估算的字节数（可选）

`AdsLiteDiscoveryDeviceInfo` 字段说明：

- `netId`：设备 AMS NetId
- `adsPort`：设备响应中的 ADS 端口（常见为 10000）
- `ipv4HostOrder`：IPv4 的主机序整型值
- `ipAddress`：来源 IP（点分十进制字符串）
- `deviceName`：设备名称（通常来自 tag `0x0005`）
- `serviceText`：系统文本（tag `0x0004`，可能由 UTF-16LE 转换）
- `runtimeVersion`：版本信息（tag `0x0003`）
- `systemId`：系统标识（tag `0x0012`）
- `rawTagMask`：已解析到的 tag 位图

返回值语义：

- `ADSERR_NOERR`：成功，且至少发现 1 台设备
- `ADSERR_CLIENT_SYNCTIMEOUT`：超时未发现设备
- `ADSERR_CLIENT_INVALIDPARM`：参数不合法

容量语义：

- 当发现数量 `count > deviceCapacity` 时，仅前 `deviceCapacity` 项写入 `pDevices`
- `pDeviceCount` 仍返回实际发现总数
- 可结合 `pBytesRequired` 判断是否需要更大缓冲区

```cpp
#include <iostream>

AdsLiteDiscoveryOptions options{};
options.timeoutMs = 2000;

AdsLiteDiscoveryDeviceInfo devices[16] = {};
uint32_t count = 0;
uint32_t bytesRequired = 0;

int64_t ret = AdsLiteDiscoverDevices("255.255.255.255",
                                     &options,
                                     devices,
                                     16,
                                     &count,
                                     &bytesRequired);

if (ret == 0) {
    std::cout << "found=" << count << " bytesRequired=" << bytesRequired << "\n";
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        const auto &d = devices[i];
        std::cout << "[" << i << "] "
                  << "ip=" << d.ipAddress
                  << " netid="
                  << static_cast<int>(d.netId.b[0]) << "."
                  << static_cast<int>(d.netId.b[1]) << "."
                  << static_cast<int>(d.netId.b[2]) << "."
                  << static_cast<int>(d.netId.b[3]) << "."
                  << static_cast<int>(d.netId.b[4]) << "."
                  << static_cast<int>(d.netId.b[5])
                  << " name=" << d.deviceName
                  << " version="
                  << static_cast<int>(d.runtimeVersion.version) << "."
                  << static_cast<int>(d.runtimeVersion.revision) << "."
                  << d.runtimeVersion.build
                  << " systemId=" << d.systemId
                  << "\n";
    }
} else if (ret == ADSERR_CLIENT_SYNCTIMEOUT) {
    std::cout << "discover timeout, no device responded" << "\n";
} else {
    std::cout << "discover failed, ret=0x" << std::hex << ret << std::dec << "\n";
}
```

与现有接口关系：

- `AdsLiteGetDeviceNetId` 保持原行为（单目标解析）
- `AdsLiteDiscoverDevices` 用于局域网枚举与批量设备信息获取

### 2.2 设备通知

通过 `AdsLiteAddNotification` / `AdsLiteDelNotification` 订阅与取消设备通知。数据变化（或按周期）时，库在通知线程上调用 `PAdsNotificationFuncEx`。

```cpp
void ADSLITE_STDCALL OnNotify(AmsAddr *pAddr,
                              AdsNotificationHeader *pNotification,
                              uint32_t hUser)
{
    (void)pAddr;
    (void)hUser;
    // 样本数据紧接在 cbSampleSize 之后，即 pNotification->data，长度为 cbSampleSize
    const uint8_t *sample = pNotification->data;
    const uint32_t sampleSize = pNotification->cbSampleSize;
    (void)sample;
    (void)sampleSize;
}

AdsNotificationAttrib attr{};
attr.cbLength = sizeof(int32_t);
attr.nTransMode = ADSTRANS_SERVERONCHA;
attr.nMaxDelay = 0;
attr.nCycleTime = 1000000; // 100 ns 单位

uint32_t hNotification = 0;
int64_t ret = AdsLiteAddNotification(port,
                                     &addr,
                                     0x4020, // indexGroup
                                     0,      // indexOffset
                                     sizeof(int32_t),
                                     &attr,
                                     &OnNotify,
                                     0,
                                     &hNotification);
if (ret == 0) {
    // ... 等待通知 ...
    AdsLiteDelNotification(port, &addr, hNotification);
}
```

行为要点：

- `AdsNotificationHeader` 字段顺序与 TwinCAT `TcAdsDef.h` 对齐：`hNotification`、`nTimeStamp`、`cbSampleSize`，随后为 `data[]`。
- 样本数据从 `AdsNotificationHeader::data` 开始（紧接在 `cbSampleSize` 之后），长度为 `cbSampleSize`。
- 订阅长度以 `AdsLiteAddNotification` 的 `length` 参数为准，`attr->cbLength` 会被忽略。
- `PAdsNotificationFuncEx` 已与 TcAdsDef 对齐（参数为非 const 指针；Windows 上为 `__stdcall` / `ADSLITE_STDCALL`）。按旧版 const 指针签名编写的回调需要改声明后才能编译。
- 回调在库的通知线程上执行；回调内不要做会阻塞该线程的同步 ADS 读写。
- `AdsLitePortClose` 会清理该端口上仍注册的本地通知映射（并尝试向目标删除）。
- 断线/重连后通知不再有效：库不会在重连后自动重新注册；standalone 在传输失败重连时会换用新连接，旧通知映射不会自动迁移到新连接。

### 3. 文件服务示例

```cpp
uint16_t port = AdsLitePortOpen();
if (port == 0) {
    return -1;
}

AdsLiteSyncSetTimeout(port, 2000);

AmsNetId target{};
if (AdsLiteInitRouting("192.168.1.1", &target) != 0) {
    AdsLitePortClose(port);
    return -1;
}

AmsAddr addr{target, 851};

const uint32_t writeFlags = ADSLITE_FOPEN_WRITE |
                            ADSLITE_FOPEN_BINARY |
                            ADSLITE_FOPEN_PLUS |
                            ADSLITE_FOPEN_ENSURE_DIR;
const uint32_t readFlags = ADSLITE_FOPEN_READ |
                           ADSLITE_FOPEN_BINARY;

uint32_t handle = 0;
int64_t ret = AdsLiteFileOpen(port,
                              &addr,
                              "C:/test/AdsLite/example_file_api/demo/result.bin",
                              writeFlags,
                              &handle);
if (ret == 0) {
    const uint8_t payload[] = {0x11, 0x22, 0x33};
    AdsLiteFileWrite(port, &addr, handle, payload, static_cast<uint32_t>(sizeof(payload)));
    AdsLiteFileClose(port, &addr, handle);
}

handle = 0;
ret = AdsLiteFileOpen(port,
                      &addr,
                      "C:/test/AdsLite/example_file_api/demo/result.bin",
                      readFlags,
                      &handle);
if (ret == 0) {
    uint8_t buffer[16] = {0};
    uint32_t bytesRead = 0;
    AdsLiteFileRead(port, &addr, handle, sizeof(buffer), buffer, &bytesRead);
    AdsLiteFileClose(port, &addr, handle);
}

char listBuffer[1024] = {0};
uint32_t bytesRequired = 0;
uint32_t itemCount = 0;
AdsLiteFileList(port,
                &addr,
                "C:/test/AdsLite/example_file_api/demo/*",
                listBuffer,
                static_cast<uint32_t>(sizeof(listBuffer)),
                &bytesRequired,
                &itemCount);

AdsLiteShutdownRouting(&target);
AdsLitePortClose(port);
```

### 4. AdsLiteFileOpen 的 openFlags 说明

`AdsLiteFileOpen` 的 `openFlags` 用于描述“以什么方式打开远端文件”。常用组合如下：

- 读取已有文件

```cpp
const uint32_t readFlags = ADSLITE_FOPEN_READ |
                           ADSLITE_FOPEN_BINARY;
```

- 覆盖写入文件，不存在时自动补建父目录

```cpp
const uint32_t writeFlags = ADSLITE_FOPEN_WRITE |
                            ADSLITE_FOPEN_BINARY |
                            ADSLITE_FOPEN_PLUS |
                            ADSLITE_FOPEN_ENSURE_DIR;
```

- 追加写入文件，不覆盖已有内容

```cpp
const uint32_t appendFlags = ADSLITE_FOPEN_APPEND |
                             ADSLITE_FOPEN_BINARY |
                             ADSLITE_FOPEN_PLUS |
                             ADSLITE_FOPEN_ENSURE_DIR;
```

各标志位含义：

- `ADSLITE_FOPEN_READ`：以读方式打开文件
- `ADSLITE_FOPEN_WRITE`：以覆盖写方式打开文件
- `ADSLITE_FOPEN_APPEND`：以追加写方式打开文件
- `ADSLITE_FOPEN_PLUS`：允许同一句柄后续读写组合操作
- `ADSLITE_FOPEN_BINARY`：按二进制模式处理文件
- `ADSLITE_FOPEN_TEXT`：按文本模式处理文件
- `ADSLITE_FOPEN_ENSURE_DIR`：当父目录不存在时，尝试自动补建父目录

使用建议：

- 读文件：`READ | BINARY`
- 写新文件或覆盖部署文件：`WRITE | BINARY | PLUS | ENSURE_DIR`
- 追加日志文件：`APPEND | BINARY | PLUS | ENSURE_DIR`

说明：

- `AdsLiteFileList` 不使用 `openFlags`。它直接通过 `pathPattern` 遍历目录，例如 `"C:/test/AdsLite/example_file_api/demo/*"`
- `AdsLiteFileDelete` 和 `AdsLiteDirDelete` 也不对外暴露 `openFlags`，删除语义由 API 自身封装
- `ADSLITE_FOPEN_ENABLE_DIR` 和 `ADSLITE_FOPEN_SHIFT_OPENPATH` 属于底层文件服务控制位，通常不建议外部业务代码直接传入 `AdsLiteFileOpen`

### 5. 文件夹操作示例

```cpp
uint16_t port = AdsLitePortOpen();
if (port == 0) {
    return -1;
}

AdsLiteSyncSetTimeout(port, 2000);

AmsNetId target{};
if (AdsLiteInitRouting("192.168.1.1", &target) != 0) {
    AdsLitePortClose(port);
    return -1;
}

AmsAddr addr{target, 851};

// 1) 创建多级目录
AdsLiteDirCreate(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_create/l1/l2");

// 2) 删除空目录本身
AdsLiteDirCreate(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_delete");
AdsLiteDirDelete(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_delete",
                 true);

// 3) 递归删除整个目录树
const uint32_t writeFlags = ADSLITE_FOPEN_WRITE |
                            ADSLITE_FOPEN_BINARY |
                            ADSLITE_FOPEN_PLUS |
                            ADSLITE_FOPEN_ENSURE_DIR;

uint32_t handle = 0;
if (AdsLiteFileOpen(port,
                    &addr,
                    "C:/test/AdsLite/example_file_api/r1/r2/r3/delete_recursive.bin",
                    writeFlags,
                    &handle) == 0) {
    const uint8_t payload[] = {0x01, 0x02, 0x03};
    AdsLiteFileWrite(port, &addr, handle, payload, static_cast<uint32_t>(sizeof(payload)));
    AdsLiteFileClose(port, &addr, handle);
}
AdsLiteDirDelete(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api",
                 true);

// 4) 仅清空目录内容，保留根目录本身
AdsLiteDirCreate(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/reg_keep_root");

handle = 0;
if (AdsLiteFileOpen(port,
                    &addr,
                    "C:/test/AdsLite/example_file_api/reg_keep_root/l1/l2/data.bin",
                    writeFlags,
                    &handle) == 0) {
    const uint8_t payload[] = {0xAA, 0xBB, 0xCC};
    AdsLiteFileWrite(port, &addr, handle, payload, static_cast<uint32_t>(sizeof(payload)));
    AdsLiteFileClose(port, &addr, handle);
}

AdsLiteDirDelete(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/reg_keep_root",
                 false);

AdsLiteShutdownRouting(&target);
AdsLitePortClose(port);
```

目录接口的语义区别：

- `AdsLiteDirCreate`：保证目录存在，可用于预创建多级目录
- `AdsLiteDirDelete(..., true)`：删除目录内容，并删除目录本身
- `AdsLiteDirDelete(..., false)`：只清空目录内容，保留目录本身

使用建议：

- 部署前预建目录：直接调用 `AdsLiteDirCreate`
- 清理整棵目录树：调用 `AdsLiteDirDelete(path, true)`
- 保留根目录结构，只删除内部产物：调用 `AdsLiteDirDelete(path, false)`

### 6. 控制后端（可选）

```powershell
$env:ADSLITE_BACKEND = "twincat"     # 或 standalone / auto
```

## 高级能力：AdsLiteStartProcess（隐藏）

`AdsLiteStartProcess` 通过系统服务 `SYSTEMSERVICE_STARTPROCESS` (500) 在目标设备上启动进程，协议与 Beckhoff AdsTool `startprocess` 对齐，请求发往 AMS 端口 10000。

```cpp
// 高级接口：一般业务无需直接使用。flags 可用 ADSLITE_STARTPROCESS_HIDDEN。
AdsLiteStartProcess(port, &addr,
                    "C:/Windows/System32/notepad.exe",
                    nullptr,   // commandLine
                    nullptr,   // workingDirectory
                    0);
```

说明：

- 载荷为 3 个小端 `uint32` 长度（不含 NUL）+ `path\0` + `cwd\0` + `args\0`
- `commandLine` / `workingDirectory` 可为 `nullptr`（按空串发送）
- 本能力默认不提供独立 example 工程

## EtherCAT Master NetId：AdsLiteListECatMasters

`AdsLiteListECatMasters` 对齐 Beckhoff AdsTool `ecat list-masters`：对目标 IPC/Runtime 的 NetId 强制走 `AMSPORT_R0_IO` (300)，索引组 `0x5000` 依次 `READDEVCOUNT` → `READDEVIDS` → 按 id 读取 type / name / netId。

与 `AdsLiteGetDeviceNetId`（UDP 查 Router NetId）不是一回事——本接口拿到的是 **ECAT Master** 的 AmsNetId，后续可对该 NetId 发起 CoE 等请求。

接口原型：

```cpp
typedef struct {
    uint16_t deviceId;
    uint16_t deviceType;
    AmsNetId netId;
    char name[256];
} AdsLiteECatMasterInfo;

int64_t AdsLiteListECatMasters(uint16_t port,
                               const AmsAddr *pAddr,
                               AdsLiteECatMasterInfo *pMasters,
                               uint32_t capacity,
                               uint32_t *pCount,
                               uint32_t *pBytesRequired);
```

参数与容量语义（对齐 `AdsLiteDiscoverDevices`）：

- `pAddr`：IPC/Runtime 地址；内部会把 port 改成 `AMSPORT_R0_IO`
- `pMasters`：输出数组，可为 `nullptr`（仅统计）
- `capacity`：可写入项数；不足时只写前 N 项，`pCount` 仍是全部数量
- `pBytesRequired`：`pCount * sizeof(AdsLiteECatMasterInfo)`（可选）

典型用法：先 list 拿到某个 Master 的 `netId`，再对它做 CoE / 其他 ECAT 相关读写。

```cpp
AdsLiteECatMasterInfo masters[8] = {};
uint32_t count = 0;
uint32_t bytesRequired = 0;
int64_t ret = AdsLiteListECatMasters(port, &ipcAddr, masters, 8, &count, &bytesRequired);
if (ret == 0 && count > 0) {
    AmsAddr ecatAddr{};
    ecatAddr.netId = masters[0].netId;
    // 再用 ecatAddr 发起 CoE 等请求……
}
```

说明：

- v1 不含 slaveCount，也不提供按 deviceId 单查
- 本能力默认不提供独立 example 工程

## 目标设备注册表：AdsLiteRegReadValue / AdsLiteRegWriteValue

按子键与值名读写目标设备 **HKLM** 下的单个注册表值。子键与值名由调用方传入，不可为空；具体路径按实际需求填写，库内不硬编码业务路径。

范围：仅 HKLM 按名读写单个值；不含 `.reg` 导入导出、删键。

接口原型：

```cpp
int64_t AdsLiteRegReadValue(uint16_t port,
                            const AmsAddr *pAddr,
                            const char *subKey,
                            const char *valueName,
                            uint32_t *pType,
                            void *pData,
                            uint32_t length,
                            uint32_t *pBytesRead);

int64_t AdsLiteRegWriteValue(uint16_t port,
                             const AmsAddr *pAddr,
                             const char *subKey,
                             const char *valueName,
                             uint32_t type,
                             const void *pData,
                             uint32_t length);
```

参数说明：

- `pAddr`：目标设备 AMS 地址
- `subKey`：HKLM 下的子键路径（不可为空）
- `valueName`：值名（不可为空）
- `type` / `pType`：值类型，见 `AdsLiteRegValueType`（与 Windows `REG_*` 数值对齐）
- `pData` / `length`：读写数据缓冲区与字节数；`REG_SZ` / `REG_EXPAND_SZ` / `REG_MULTI_SZ` 等字符串数据通常含结尾 `'\0'`
- 读时 `length` 为 0 且 `pData` 为 `nullptr`：可只查询所需长度（`pBytesRead`）
- 读时缓冲不足：返回 `ADSERR_DEVICE_INVALIDSIZE`，`pBytesRead` 仍写入所需长度
- 值不存在：返回 `ADSERR_DEVICE_NOTFOUND`

典型用法：

```cpp
// subKey / valueName 由调用方按实际路径填写（以下为占位示例）
const char *subKey = "SOFTWARE\\MyApp\\Settings";
const char *valueName = "DeviceName";
const char value[] = "my-device"; // 含结尾 '\0'

int64_t ret = AdsLiteRegWriteValue(port,
                                   &addr,
                                   subKey,
                                   valueName,
                                   ADSLITE_REG_SZ,
                                   value,
                                   static_cast<uint32_t>(sizeof(value)));

uint32_t type = 0;
uint32_t bytesRequired = 0;
ret = AdsLiteRegReadValue(port, &addr, subKey, valueName, &type, nullptr, 0, &bytesRequired);
if (ret == ADSERR_DEVICE_INVALIDSIZE && bytesRequired > 0) {
    std::vector<char> buffer(bytesRequired);
    uint32_t bytesRead = 0;
    ret = AdsLiteRegReadValue(port,
                              &addr,
                              subKey,
                              valueName,
                              &type,
                              buffer.data(),
                              static_cast<uint32_t>(buffer.size()),
                              &bytesRead);
}
```

说明：

- 本能力默认不提供独立 example 工程

## 项目结构

```text
AdsLiteAPI.h
AdsLiteAPI.cpp
AdsLiteDef.h
backend/
standalone/
TcAdsDll/
example/
CMakeLists.txt
```

## 许可证

MIT，见 `LICENSE`。
