# ADSLite

English | [中文](README.zh-CN.md)

ADSLite is a lightweight ADS communication library that provides a unified C API and automatically selects a backend at runtime based on the environment:

- `standalone` backend: uses the in-project `standalone/` protocol stack.
- `twincat` backend: on Windows, calls the TwinCAT ADS API through the `TcAdsDll` import library.

## Main Capabilities

- Unified API: `AdsLiteAPI.h`
- Routing helpers: `AdsLiteInitRouting` / `AdsLiteInitRoutingEx` / `AdsLiteShutdownRouting`
- Synchronous read/write: `AdsLiteSyncReadReq` / `AdsLiteSyncWriteReq` / `AdsLiteSyncReadWriteReq`
- Device notifications: `AdsLiteAddNotification` / `AdsLiteDelNotification`
- Variable read/write by name / by handle
- System service process start: `AdsLiteStartProcess` (advanced/hidden capability)
- EtherCAT Master enumeration: `AdsLiteListECatMasters`
- Target-device HKLM registry read/write by name: `AdsLiteRegReadValue` / `AdsLiteRegWriteValue`
- Runtime backend auto-selection and forced override

## Backend Selection Rules

- Environment variable `ADSLITE_BACKEND`: `auto` (default) / `standalone` / `twincat`
- `auto` mode:
- On Windows, when the listener on `48898` is `TCATSysSrv.exe` and the TwinCAT backend is available, select `twincat`
- Otherwise select `standalone`
- Non-Windows: `standalone` only

## Build

### General Build

```powershell
mkdir build
cd build
cmake ..
cmake --build .
```

### Windows + TcAdsDll Build Notes

The project currently looks up TwinCAT SDK files via fixed relative paths inside the repository:

- Header: `TcAdsDll/Include/TcAdsAPI.h`
- 32-bit import library: `TcAdsDll/Lib/TcAdsDll.lib`
- 64-bit import library: `TcAdsDll/x64/lib/TcAdsDll.lib`

Behavior in `CMakeLists.txt`:

- Option `ADSLITE_ENABLE_TWINCAT` defaults to `ON`
- If the header and the matching-architecture import library both exist, the compile macro `ADSLITE_TWINCAT_ENABLED=1` is set
- Otherwise it automatically falls back to `ADSLITE_TWINCAT_ENABLED=0` (standalone only)

You can control this explicitly with:

```powershell
cmake -S . -B build -DADSLITE_ENABLE_TWINCAT=ON
cmake --build build
```

## TcAdsDll Installation and Runtime Dependencies

### Compile-Time Check

Any of the following architecture combinations is enough to enable the TwinCAT backend:

- x86: `TcAdsDll/Include/TcAdsAPI.h` + `TcAdsDll/Lib/TcAdsDll.lib`
- x64: `TcAdsDll/Include/TcAdsAPI.h` + `TcAdsDll/x64/lib/TcAdsDll.lib`

### Runtime Check

When the TwinCAT backend is enabled, the process must be able to load `TcAdsDll.dll` at runtime.

Recommended approaches:

- Place the matching-architecture `TcAdsDll.dll` in the same directory as the executable
- Or add the DLL directory to `PATH`
- Or ensure the TwinCAT install directory is on the system DLL search path

If the DLL cannot be found at runtime, Windows will fail at load time (even if compile and link succeeded).

## How to Integrate

### 1. Include Headers

```cpp
#include "AdsLiteAPI.h"
#include "AdsLiteDef.h"
```

### 2. Initialization and Communication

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

#### Routing Initialization and `AdsLiteInitRoutingEx`

`AdsLiteInitRouting` behavior is unchanged: on the standalone backend, when registering a return route with the target, it still always uses the default Windows account `Administrator` / `1`; on the TwinCAT backend it still only resolves the target NetId, and routing remains managed by TwinCAT itself.

When the target device’s Windows account is not the default above, use `AdsLiteInitRoutingEx` instead so the standalone backend can register the return route with the caller-provided username/password:

```c
ADS_LITE_API int64_t AdsLiteInitRoutingEx(const char *addr, AmsNetId *ams,
                                          const char *username, const char *password);
```

Behavior notes:

- standalone: uses the provided `username` / `password` to perform UDP remote route registration against the target, then adds a local route.
- Defaults are used only when the corresponding argument is `NULL` (username `Administrator`, password `1`). An empty string `""` is sent to the target as-is and is not replaced with the default.
- The TwinCAT backend ignores and does not store these two parameters; behavior matches `AdsLiteInitRouting`.
- Callers do not need to distinguish which backend is currently selected. If TwinCAT is requested via `ADSLITE_BACKEND=twincat` but runtime detection fails and the library falls back to standalone, the credentials passed to `AdsLiteInitRoutingEx` are still used.
- Credentials are used only for this remote registration and are not retained long-term inside the library; the password is not written to logs.
- When remote registration fails (including account errors), the API returns failure immediately and does not proceed to add a local route. The current implementation does not treat remote registration failure as “route already exists” and skip it.

Example:

```cpp
uint16_t port = AdsLitePortOpen();
if (port == 0) {
    return -1;
}

AmsNetId target{};
// Use Ex when the target Windows account is not the default Administrator/1
if (AdsLiteInitRoutingEx("192.168.1.1", &target, "MyUser", "MyPassword") != 0) {
    AdsLitePortClose(port);
    return -1;
}

// ... read/write communication ...

AdsLiteShutdownRouting(&target);
AdsLitePortClose(port);
```

Transport failures or reconnect failures (DNS resolution failure, TCP connection failure, and reconnect after a write length mismatch) return error codes such as `GLOBALERR_TARGET_PORT` and `GLOBALERR_NO_MEMORY`; they do not throw C++ exceptions to the caller. When the socket is already closed or invalid, or the connection has been torn down, read/write return error codes instead of crashing inside `sendto`.

### 2.1 Broadcast Device Discovery (Fixed Structure Return)

`AdsLiteDiscoverDevices` collects all responding devices within the given timeout window
and returns fixed structure fields (IP, NetId, name, version, systemId, etc.).

API prototype:

```cpp
int64_t AdsLiteDiscoverDevices(const char *broadcastOrSubnet,
                               const AdsLiteDiscoveryOptions *pOptions,
                               AdsLiteDiscoveryDeviceInfo *pDevices,
                               uint32_t deviceCapacity,
                               uint32_t *pDeviceCount,
                               uint32_t *pBytesRequired);
```

Parameter notes:

- `broadcastOrSubnet`: broadcast address or resolvable hostname; `"255.255.255.255"` is recommended
- `pOptions`: optional; when `nullptr` is passed, defaults to `timeoutMs=2000`
- `pDevices`: output array; may be `nullptr` (count only)
- `deviceCapacity`: maximum number of items that can be written to `pDevices`
- `pDeviceCount`: actual number of devices discovered (required)
- `pBytesRequired`: estimated byte count based on the actual discovery count (optional)

`AdsLiteDiscoveryDeviceInfo` field notes:

- `netId`: device AMS NetId
- `adsPort`: ADS port from the device response (commonly 10000)
- `ipv4HostOrder`: IPv4 as a host-order integer
- `ipAddress`: source IP (dotted-decimal string)
- `deviceName`: device name (usually from tag `0x0005`)
- `serviceText`: system text (tag `0x0004`, may be converted from UTF-16LE)
- `runtimeVersion`: version information (tag `0x0003`)
- `systemId`: system identifier (tag `0x0012`)
- `rawTagMask`: bitmap of tags that were parsed

Return-value semantics:

- `ADSERR_NOERR`: success, and at least 1 device was discovered
- `ADSERR_CLIENT_SYNCTIMEOUT`: timed out with no devices discovered
- `ADSERR_CLIENT_INVALIDPARM`: invalid parameters

Capacity semantics:

- When the discovery count `count > deviceCapacity`, only the first `deviceCapacity` items are written to `pDevices`
- `pDeviceCount` still returns the actual total discovered
- Combined with `pBytesRequired`, you can tell whether a larger buffer is needed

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

Relationship to existing APIs:

- `AdsLiteGetDeviceNetId` keeps its original behavior (single-target resolution)
- `AdsLiteDiscoverDevices` is for LAN enumeration and bulk device-info retrieval

### 2.2 Device Notifications

Subscribe and unsubscribe to device notifications with `AdsLiteAddNotification` / `AdsLiteDelNotification`. When data changes (or on a cycle), the library invokes `PAdsNotificationFuncEx` on the notification thread.

```cpp
void ADSLITE_STDCALL OnNotify(AmsAddr *pAddr,
                              AdsNotificationHeader *pNotification,
                              uint32_t hUser)
{
    (void)pAddr;
    (void)hUser;
    // Sample data follows immediately after cbSampleSize, i.e. pNotification->data, with length cbSampleSize
    const uint8_t *sample = pNotification->data;
    const uint32_t sampleSize = pNotification->cbSampleSize;
    (void)sample;
    (void)sampleSize;
}

AdsNotificationAttrib attr{};
attr.cbLength = sizeof(int32_t);
attr.nTransMode = ADSTRANS_SERVERONCHA;
attr.nMaxDelay = 0;
attr.nCycleTime = 1000000; // 100 ns units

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
    // ... wait for notifications ...
    AdsLiteDelNotification(port, &addr, hNotification);
}
```

Behavior notes:

- `AdsNotificationHeader` field order aligns with TwinCAT `TcAdsDef.h`: `hNotification`, `nTimeStamp`, `cbSampleSize`, followed by `data[]`.
- Sample data starts at `AdsNotificationHeader::data` (immediately after `cbSampleSize`), with length `cbSampleSize`.
- The subscription length is taken from the `length` parameter of `AdsLiteAddNotification`; `attr->cbLength` is ignored.
- `PAdsNotificationFuncEx` is aligned with TcAdsDef (parameters are non-const pointers; on Windows it is `__stdcall` / `ADSLITE_STDCALL`). Callbacks written against the older const-pointer signature need their declaration updated to compile.
- The callback runs on the library’s notification thread; do not perform synchronous ADS read/write that would block that thread inside the callback.
- `AdsLitePortClose` cleans up local notification mappings still registered on that port (and attempts to delete them on the target).
- After disconnect/reconnect, notifications are no longer valid: the library does not automatically re-register after reconnect; standalone uses a new connection when reconnecting after a transport failure, and old notification mappings are not automatically migrated to the new connection.

### 3. File Service Example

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

### 4. AdsLiteFileOpen openFlags Notes

The `openFlags` of `AdsLiteFileOpen` describe “how to open the remote file”. Common combinations:

- Read an existing file

```cpp
const uint32_t readFlags = ADSLITE_FOPEN_READ |
                           ADSLITE_FOPEN_BINARY;
```

- Overwrite a file; automatically create missing parent directories

```cpp
const uint32_t writeFlags = ADSLITE_FOPEN_WRITE |
                            ADSLITE_FOPEN_BINARY |
                            ADSLITE_FOPEN_PLUS |
                            ADSLITE_FOPEN_ENSURE_DIR;
```

- Append to a file without overwriting existing content

```cpp
const uint32_t appendFlags = ADSLITE_FOPEN_APPEND |
                             ADSLITE_FOPEN_BINARY |
                             ADSLITE_FOPEN_PLUS |
                             ADSLITE_FOPEN_ENSURE_DIR;
```

Flag meanings:

- `ADSLITE_FOPEN_READ`: open the file for reading
- `ADSLITE_FOPEN_WRITE`: open the file for overwrite writing
- `ADSLITE_FOPEN_APPEND`: open the file for append writing
- `ADSLITE_FOPEN_PLUS`: allow subsequent combined read/write operations on the same handle
- `ADSLITE_FOPEN_BINARY`: handle the file in binary mode
- `ADSLITE_FOPEN_TEXT`: handle the file in text mode
- `ADSLITE_FOPEN_ENSURE_DIR`: when the parent directory does not exist, attempt to create it automatically

Usage tips:

- Read a file: `READ | BINARY`
- Write a new file or overwrite a deployment file: `WRITE | BINARY | PLUS | ENSURE_DIR`
- Append to a log file: `APPEND | BINARY | PLUS | ENSURE_DIR`

Notes:

- `AdsLiteFileList` does not use `openFlags`. It walks the directory directly via `pathPattern`, for example `"C:/test/AdsLite/example_file_api/demo/*"`
- `AdsLiteFileDelete` and `AdsLiteDirDelete` also do not expose `openFlags`; delete semantics are encapsulated by the APIs themselves
- `ADSLITE_FOPEN_ENABLE_DIR` and `ADSLITE_FOPEN_SHIFT_OPENPATH` are low-level file-service control bits; external application code usually should not pass them directly to `AdsLiteFileOpen`

### 5. Directory Operation Example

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

// 1) Create multi-level directories
AdsLiteDirCreate(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_create/l1/l2");

// 2) Delete an empty directory itself
AdsLiteDirCreate(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_delete");
AdsLiteDirDelete(port,
                 &addr,
                 "C:/test/AdsLite/example_file_api/case_dir_delete",
                 true);

// 3) Recursively delete an entire directory tree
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

// 4) Clear directory contents only, keep the root directory itself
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

Semantic differences for directory APIs:

- `AdsLiteDirCreate`: ensures the directory exists; can be used to pre-create multi-level directories
- `AdsLiteDirDelete(..., true)`: deletes directory contents and the directory itself
- `AdsLiteDirDelete(..., false)`: clears directory contents only and keeps the directory itself

Usage tips:

- Pre-create directories before deployment: call `AdsLiteDirCreate` directly
- Clean an entire directory tree: call `AdsLiteDirDelete(path, true)`
- Keep the root directory structure and delete only internal artifacts: call `AdsLiteDirDelete(path, false)`

### 6. Control the Backend (Optional)

```powershell
$env:ADSLITE_BACKEND = "twincat"     # or standalone / auto
```

## Advanced Capability: AdsLiteStartProcess (Hidden)

`AdsLiteStartProcess` starts a process on the target device via the system service `SYSTEMSERVICE_STARTPROCESS` (500). The protocol aligns with Beckhoff AdsTool `startprocess`, and the request is sent to AMS port 10000.

```cpp
// Advanced API: general applications usually do not need this directly. flags may use ADSLITE_STARTPROCESS_HIDDEN.
AdsLiteStartProcess(port, &addr,
                    "C:/Windows/System32/notepad.exe",
                    nullptr,   // commandLine
                    nullptr,   // workingDirectory
                    0);
```

Notes:

- Payload is 3 little-endian `uint32` lengths (excluding NUL) + `path\0` + `cwd\0` + `args\0`
- `commandLine` / `workingDirectory` may be `nullptr` (sent as empty strings)
- This capability does not provide a standalone example project by default

## EtherCAT Master NetId: AdsLiteListECatMasters

`AdsLiteListECatMasters` aligns with Beckhoff AdsTool `ecat list-masters`: for the target IPC/Runtime NetId it always uses `AMSPORT_R0_IO` (300), and with index group `0x5000` it runs `READDEVCOUNT` → `READDEVIDS` → then reads type / name / netId by id.

This is not the same as `AdsLiteGetDeviceNetId` (UDP lookup of the Router NetId)—this API returns the AmsNetId of an **ECAT Master**, which can later be used for CoE and other requests against that NetId.

API prototype:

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

Parameter and capacity semantics (aligned with `AdsLiteDiscoverDevices`):

- `pAddr`: IPC/Runtime address; internally the port is changed to `AMSPORT_R0_IO`
- `pMasters`: output array; may be `nullptr` (count only)
- `capacity`: number of writable items; when insufficient, only the first N items are written while `pCount` remains the full count
- `pBytesRequired`: `pCount * sizeof(AdsLiteECatMasterInfo)` (optional)

Typical usage: list first to obtain a Master’s `netId`, then perform CoE / other ECAT-related read/write against it.

```cpp
AdsLiteECatMasterInfo masters[8] = {};
uint32_t count = 0;
uint32_t bytesRequired = 0;
int64_t ret = AdsLiteListECatMasters(port, &ipcAddr, masters, 8, &count, &bytesRequired);
if (ret == 0 && count > 0) {
    AmsAddr ecatAddr{};
    ecatAddr.netId = masters[0].netId;
    // Then use ecatAddr to issue CoE and other requests...
}
```

Notes:

- v1 does not include slaveCount, and does not provide single lookup by deviceId
- This capability does not provide a standalone example project by default

## Target Device Registry: AdsLiteRegReadValue / AdsLiteRegWriteValue

Read and write a single registry value under the target device’s **HKLM** by subkey and value name. Subkey and value name are provided by the caller and must not be empty; fill in the concrete path as needed—the library does not hard-code business paths.

Scope: HKLM single-value read/write by name only; no `.reg` import/export or key deletion.

API prototypes:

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

Parameter notes:

- `pAddr`: target device AMS address
- `subKey`: subkey path under HKLM (must not be empty)
- `valueName`: value name (must not be empty)
- `type` / `pType`: value type; see `AdsLiteRegValueType` (numeric values aligned with Windows `REG_*`)
- `pData` / `length`: read/write data buffer and byte count; string data such as `REG_SZ` / `REG_EXPAND_SZ` / `REG_MULTI_SZ` usually includes a trailing `'\0'`
- On read, when `length` is 0 and `pData` is `nullptr`: you can query only the required length (`pBytesRead`)
- On read, when the buffer is too small: returns `ADSERR_DEVICE_INVALIDSIZE`, and `pBytesRead` still receives the required length
- When the value does not exist: returns `ADSERR_DEVICE_NOTFOUND`

Typical usage:

```cpp
// subKey / valueName are filled in by the caller for the real path (placeholders below)
const char *subKey = "SOFTWARE\\MyApp\\Settings";
const char *valueName = "DeviceName";
const char value[] = "my-device"; // includes trailing '\0'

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

Notes:

- This capability does not provide a standalone example project by default

## Project Structure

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

## License

MIT; see `LICENSE`.
