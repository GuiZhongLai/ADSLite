/**
 * @file AdsLiteAPI.h
 * @brief AdsLite 高级 ADS API 接口
 *
 * 本文件提供了一套简化的 C 风格 API，用于与 TwinCAT ADS 设备进行通信。
 * API 设计遵循以下原则：
 * - 简单的初始化流程
 * - 统一错误码返回
 * - 清晰的资源管理
 *
 * @note 使用前请先调用 AdsLiteInitRouting() 初始化路由
 * @note 不再需要通信时调用 AdsLiteShutdownRouting() 清理资源
 */

#ifndef ADS_LITE_API_H
#define ADS_LITE_API_H

#include "AdsLiteDef.h"

#include <stddef.h>

#if defined(_WIN32) || defined(_WIN64)
#ifdef ADS_LITE_BUILD_DLL
#define ADS_LITE_API __declspec(dllexport)
#else
#define ADS_LITE_API __declspec(dllimport)
#endif
#else
#if __GNUC__ >= 4
#define ADS_LITE_API __attribute__((visibility("default")))
#else
#define ADS_LITE_API
#endif
#endif

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief 获取目标设备的 AMS NetId
     *
     * 通过 UDP 广播查询获取目标设备的 AMS NetId。
     * 这是初始化路由前的第一步操作。
     *
     * @param[in] addr 目标设备的 IP 地址或主机名
     * @param[out] ams 指向 AmsNetId 结构体的指针，成功时将填充目标设备的 NetId
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功
     *         - 其他值: 参见 ADS Return Codes
     */
    ADS_LITE_API int64_t AdsLiteGetDeviceNetId(const char *addr, AmsNetId *ams);

    /**
     * @brief 广播发现目标设备并返回固定信息结构
     *
     * 通过 UDP 广播向 48899 端口发送 SERVERINFO 请求，
     * 在超时窗口内收集全部响应设备信息。
     *
     * @param[in] broadcastOrSubnet 广播地址或可解析主机名（例如 "255.255.255.255"）
     * @param[in] pOptions 发现参数，传 nullptr 时使用默认参数（timeoutMs=2000）
     * @param[out] pDevices 输出数组（可为 nullptr，用于仅统计）
     * @param[in] deviceCapacity pDevices 的可写项数量
     * @param[out] pDeviceCount 实际发现设备数（必填）
     * @param[out] pBytesRequired 按发现总数计算所需字节数（可为 nullptr）
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功（发现到至少 1 台）
     *         - ADSERR_CLIENT_SYNCTIMEOUT (0x745): 超时未发现设备
     *         - ADSERR_CLIENT_INVALIDPARM (0x741): 参数无效
     */
    ADS_LITE_API int64_t AdsLiteDiscoverDevices(const char *broadcastOrSubnet,
                                                const AdsLiteDiscoveryOptions *pOptions,
                                                AdsLiteDiscoveryDeviceInfo *pDevices,
                                                uint32_t deviceCapacity,
                                                uint32_t *pDeviceCount,
                                                uint32_t *pBytesRequired);

    /**
     * @brief 获取目标设备平台 ID
     *
     * platformId 建议配合 ADSPLATFORMID 枚举常量使用，
     * 避免外部直接硬编码平台数值。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[out] pPlatformId 输出平台 ID
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteGetTargetPlatformId(uint16_t port,
                                                    const AmsAddr *pAddr,
                                                    ADSPLATFORMID *pPlatformId);

    /**
     * @brief 获取目标设备 systemId
     *
     * systemId 是设备的唯一标识符，格式为 GUID 字符串：
     * "XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX"
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[out] pSystemId 输出字符串缓冲区
     * @param[in] systemIdBufferLength 输出缓冲区长度，建议使用
     *                                ADSLITE_SYSTEM_ID_BUFFER_LENGTH
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteGetTargetSystemId(uint16_t port,
                                                  const AmsAddr *pAddr,
                                                  char *pSystemId,
                                                  uint32_t systemIdBufferLength);

    /**
     * @brief 初始化 ADS 路由
     *
     * 完整的路由初始化流程：
     * 1. 获取目标设备的 AMS NetId
     * 2. 确定本地 IP 地址
     * 3. 配置本地路由表
     * 4. 配置远程路由表
     *
     * @param[in] addr 目标设备的 IP 地址或主机名
     * @param[out] ams 指向 AmsNetId 结构体的指针
     *                    输入时：指定目标设备的 AMS NetId（可由 AdsLiteGetDeviceNetId 获取）
     *                    输出时：成功初始化后保持不变
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功
     *         - ADSERR_CLIENT_ERROR (0x740): 本地 IP 不匹配
     *         - 其他值: 参见 ADS Return Codes
     *
     * @note 调用此函数前，可以先调用 AdsLiteGetDeviceNetId 获取设备的 NetId
     * @note 目标设备 platformId 和 systemId 在首次查询时按需读取并缓存
     * @note 不再需要通信时，必须调用 AdsLiteShutdownRouting() 清理资源
     *
     * @code
     * // 使用示例
     * AmsNetId targetAms;
     * int64_t result = AdsLiteInitRouting("192.168.1.1", &targetAms);
     * if (result == 0) {
     *     // 初始化成功，可以进行读写操作
     * } else {
     *     // 处理错误
     * }
     * @endcode
     */
    ADS_LITE_API int64_t AdsLiteInitRouting(const char *addr, AmsNetId *ams);

    /**
     * @brief 初始化 ADS 路由（可指定目标 Windows 账户）
     *
     * 与 AdsLiteInitRouting 相同完成路由初始化；在 standalone 后端向目标注册回程路由时，
     * 使用传入的用户名/密码。TwinCAT 后端忽略这两个参数（不发送、不保存），行为与
     * AdsLiteInitRouting 一致。调用方无需关心当前选中的后端；若请求 TwinCAT 但运行时
     * 回退到 standalone，则仍会使用此处传入的凭证。
     *
     * @param[in] addr 目标设备的 IP 地址或主机名
     * @param[out] ams 指向 AmsNetId 结构体的指针
     * @param[in] username 目标 Windows 用户名；为 NULL 时使用默认 Administrator。
     *                     空字符串 "" 会原样发送，不会替换为默认值。
     * @param[in] password 目标 Windows 密码；为 NULL 时使用默认 1。
     *                     空字符串 "" 会原样发送，不会替换为默认值。
     * @return 返回错误码，0 表示成功
     *
     * @note 凭证仅用于本次远程路由注册，不会在库内长期保存；密码不会写入日志。
     * @note standalone 下远程注册失败（含账户错误）会直接返回失败，不会继续 AddLocalRoute。
     * @note AdsLiteInitRouting() 在 standalone 下仍固定使用 Administrator / 1。
     *
     * @code
     * AmsNetId targetAms;
     * int64_t result = AdsLiteInitRoutingEx("192.168.1.1", &targetAms,
     *                                       "MyUser", "MyPassword");
     * if (result == 0) {
     *     // 初始化成功
     * }
     * @endcode
     */
    ADS_LITE_API int64_t AdsLiteInitRoutingEx(const char *addr,
                                              AmsNetId *ams,
                                              const char *username,
                                              const char *password);

    /**
     * @brief 关闭 ADS 路由
     *
     * 清理路由表资源，包括：
     * - 删除本地路由表项
     * - 通知远程设备删除路由
     *
     * @param[in] ams 目标设备的 AMS NetId（由 AdsLiteInitRouting 使用）
     * @return 无返回值
     *
     * @warning 在程序退出或不再需要与目标设备通信时，必须调用此函数
     *
     * @code
     * // 使用示例
     * AdsLiteShutdownRouting(&targetAms);
     * @endcode
     */
    ADS_LITE_API void AdsLiteShutdownRouting(AmsNetId *ams);

    /**
     * @brief 设置本地 AMS 地址
     *
     * 手动设置本地 AMS NetId。通常在 AdsLiteInitRouting 中自动设置，
     * 但某些场景可能需要手动控制。
     *
     * @param[in] addr 本地 IP 地址或 NetId 字符串（如 "192.168.1.100.1.1"）
     */
    ADS_LITE_API void AdsLiteSetLocalAddress(const char *addr);

    /**
     * @brief 获取本地 AMS 地址
     *
     * 查询指定端口的本地 AMS 地址。
     *
     * @param[in] port 本地端口号（由 AdsLitePortOpen 返回）
     * @param[out] pAddr 指向 AmsAddr 结构体的指针，将填充本地地址信息
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功
     *         - ADSERR_CLIENT_PORTNOTOPEN (0x748): 端口未打开
     */
    ADS_LITE_API int64_t AdsLiteGetLocalAddress(uint16_t port, AmsAddr *pAddr);

    /**
     * @brief 打开 ADS 端口
     *
     * 打开一个本地端口用于 ADS 通信。端口号用于标识本地通信端点。
     *
     * @return 成功时返回打开的端口号（范围 30000-32767）
     *         失败时返回 0
     *
     * @note 每个线程应使用独立的端口
     * @note 使用完毕后必须调用 AdsLitePortClose() 关闭端口
     *
     * @code
     * // 使用示例
     * uint16_t port = AdsLitePortOpen();
     * if (port != 0) {
     *     // 端口打开成功
     * }
     * @endcode
     */
    ADS_LITE_API uint16_t AdsLitePortOpen();

    /**
     * @brief 关闭 ADS 端口
     *
     * 关闭之前打开的端口，释放相关资源。
     *
     * @param[in] port 要关闭的端口号
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功
     *         - ADSERR_CLIENT_PORTNOTOPEN (0x748): 端口未打开
     */
    ADS_LITE_API int64_t AdsLitePortClose(uint16_t port);

    /**
     * @brief 设置同步操作超时时间
     *
     * 设置指定端口上同步 ADS 操作的默认超时时间。
     *
     * @param[in] port 本地端口号
     * @param[in] timeout 超时时间（毫秒），建议范围 100-5000
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteSyncSetTimeout(uint16_t port, uint32_t timeout);

    /**
     * @brief 获取同步操作超时时间
     *
     * 查询指定端口上同步 ADS 操作的默认超时时间。
     *
     * @param[in] port 本地端口号
     * @param[out] pTimeout 指向超时时间变量的指针（毫秒）
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteSyncGetTimeout(uint16_t port, uint32_t *pTimeout);

    /**
     * @brief 读取数据
     *
     * 从 ADS 设备的指定索引组/偏移位置同步读取数据。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组（Index Group）
     * @param[in] indexOffset 索引偏移（Index Offset）
     * @param[in] length 要读取的字节数
     * @param[out] pData 读取数据的缓冲区
     * @param[out] pBytesRead 实际读取的字节数（可为 nullptr）
     * @return 返回错误码，0 表示成功
     *         - ADSERR_NOERR (0x00): 成功
     *         - ADSERR_DEVICE_INVALIDSIZE (0x705): 长度参数无效
     *         - 其他值: 参见 ADS Return Codes
     */
    ADS_LITE_API int64_t AdsLiteSyncReadReq(uint16_t port,
                                            const AmsAddr *pAddr,
                                            uint32_t indexGroup,
                                            uint32_t indexOffset,
                                            uint32_t length,
                                            void *pData,
                                            uint32_t *pBytesRead);

    /**
     * @brief 写入数据
     *
     * 向 ADS 设备的指定索引组/偏移位置同步写入数据。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组（Index Group）
     * @param[in] indexOffset 索引偏移（Index Offset）
     * @param[in] length 要写入的字节数
     * @param[in] pBuffer 要写入的数据缓冲区
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteSyncWriteReq(uint16_t port,
                                             const AmsAddr *pAddr,
                                             uint32_t indexGroup,
                                             uint32_t indexOffset,
                                             uint32_t length,
                                             const void *pBuffer);

    /**
     * @brief 读写数据
     *
     * 向 ADS 设备写入数据并同时读取响应数据。
     * 适用于需要读取写入结果的场景。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组（Index Group）
     * @param[in] indexOffset 索引偏移（Index Offset）
     * @param[in] readLength 要读取的字节数
     * @param[out] pReadData 读取数据的缓冲区
     * @param[in] writeLength 要写入的字节数
     * @param[in] pWriteData 要写入的数据缓冲区
     * @param[out] pBytesRead 实际读取的字节数（可为 nullptr）
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteSyncReadWriteReq(uint16_t port,
                                                 const AmsAddr *pAddr,
                                                 uint32_t indexGroup,
                                                 uint32_t indexOffset,
                                                 uint32_t readLength,
                                                 void *pReadData,
                                                 uint32_t writeLength,
                                                 const void *pWriteData,
                                                 uint32_t *pBytesRead);

    /**
     * @brief 读取设备状态
     *
     * 查询 ADS 设备的当前状态。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[out] pAdsState 指向 ADS 状态的指针（ADSSTATE 枚举）
     * @param[out] pDeviceState 指向设备状态的指针
     * @return 返回错误码，0 表示成功
     *
     * @see ADSSTATE 枚举定义
     */
    ADS_LITE_API int64_t AdsLiteSyncReadStateReq(uint16_t port,
                                                 const AmsAddr *pAddr,
                                                 uint16_t *pAdsState,
                                                 uint16_t *pDeviceState);

    /**
     * @brief 写入控制命令
     *
     * 向 ADS 设备写入控制命令和可选数据。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] adsState 要设置的 ADS 状态
     * @param[in] deviceState 要设置的设备状态
     * @param[in] length 数据长度（字节）
     * @param[in] pData 控制数据缓冲区（可为 nullptr）
     * @return 返回错误码，0 表示成功
     *
     * @see ADSSTATE 枚举定义
     */
    ADS_LITE_API int64_t AdsLiteSyncWriteControlReq(uint16_t port,
                                                    const AmsAddr *pAddr,
                                                    uint16_t adsState,
                                                    uint16_t deviceState,
                                                    uint32_t length,
                                                    const void *pData);

    // =========================================================================
    // 文件服务 API
    // =========================================================================

    /**
     * @brief 打开目标设备上的文件
     *
     * 通过 ADS 系统服务打开远端文件并返回文件句柄。
     * 打开标志位定义见 AdsLiteDef.h::AdsLiteFileOpenFlags。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] remotePath 远端文件路径
     * @param[in] openFlags 打开标志，建议使用 AdsLiteFileOpenFlags 组合
     *                    例如覆盖写入使用：
     *                    ADSLITE_FOPEN_WRITE | ADSLITE_FOPEN_BINARY |
     *                    ADSLITE_FOPEN_PLUS | ADSLITE_FOPEN_ENSURE_DIR
     * @param[out] pFileHandle 文件句柄
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileOpen(uint16_t port,
                                         const AmsAddr *pAddr,
                                         const char *remotePath,
                                         uint32_t openFlags,
                                         uint32_t *pFileHandle);

    /**
     * @brief 关闭目标设备上的文件句柄
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] fileHandle 文件句柄
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileClose(uint16_t port,
                                          const AmsAddr *pAddr,
                                          uint32_t fileHandle);

    /**
     * @brief 读取目标设备文件内容
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] fileHandle 文件句柄
     * @param[in] length 读取字节数
     * @param[out] pData 读取缓冲区
     * @param[out] pBytesRead 实际读取字节数（可为 nullptr）
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileRead(uint16_t port,
                                         const AmsAddr *pAddr,
                                         uint32_t fileHandle,
                                         uint32_t length,
                                         void *pData,
                                         uint32_t *pBytesRead);

    /**
     * @brief 向目标设备文件写入内容
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] fileHandle 文件句柄
     * @param[in] pData 待写入数据
     * @param[in] length 写入字节数
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileWrite(uint16_t port,
                                          const AmsAddr *pAddr,
                                          uint32_t fileHandle,
                                          const void *pData,
                                          uint32_t length);

    /**
     * @brief 删除目标设备上的文件
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] remotePath 远端文件路径
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileDelete(uint16_t port,
                                           const AmsAddr *pAddr,
                                           const char *remotePath);

    /**
     * @brief 创建目标设备上的目录
     *
     * 该接口通过文件服务保证目录存在，适用于部署前预创建目录。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] remoteDirPath 远端目录路径
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteDirCreate(uint16_t port,
                                          const AmsAddr *pAddr,
                                          const char *remoteDirPath);

    /**
     * @brief 删除目标设备上的目录内容，并可选删除目录本身
     *
     * 内部先递归删除目录下所有文件与子目录，再根据 deleteDirSelf
     * 决定是否删除 remoteDirPath 本身。目录不存在返回成功。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] remoteDirPath 远端目录路径
     * @param[in] deleteDirSelf true=删除目录本身，false=仅清空目录内容
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteDirDelete(uint16_t port,
                                          const AmsAddr *pAddr,
                                          const char *remoteDirPath,
                                          bool deleteDirSelf);

    /**
     * @brief 重命名目标设备上的文件
     *
     * 当前实现采用“复制到新路径后删除旧文件”的语义。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] sourcePath 原始文件路径
     * @param[in] targetPath 目标文件路径
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileRename(uint16_t port,
                                           const AmsAddr *pAddr,
                                           const char *sourcePath,
                                           const char *targetPath);

    /**
     * @brief 获取目录下文件名列表
     *
     * 内部会使用文件服务遍历接口聚合结果。
     * 结果以 '\n' 分隔写入缓冲区。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址
     * @param[in] pathPattern 路径或通配路径（例如 "C:/TwinCAT/3.1/Boot/*"）
     * @param[out] pNameBuffer 输出缓冲区（可为 nullptr，用于仅查询所需长度）
     * @param[in] nameBufferLength 输出缓冲区长度
     * @param[out] pBytesRequired 需要的总字节数（含末尾 '\0'）
     * @param[out] pItemCount 文件项数量
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteFileList(uint16_t port,
                                         const AmsAddr *pAddr,
                                         const char *pathPattern,
                                         char *pNameBuffer,
                                         uint32_t nameBufferLength,
                                         uint32_t *pBytesRequired,
                                         uint32_t *pItemCount);


    // =========================================================================
    // 系统服务高级 API（隐藏能力，一般业务无需直接使用）
    // =========================================================================

    /**
     * @brief 在目标设备上启动进程（高级/隐藏能力）
     *
     * 通过系统服务 SYSTEMSERVICE_STARTPROCESS (500) 发起 SyncWriteReq，
     * 载荷布局与 Beckhoff AdsTool startprocess 一致：
     * 3 个小端 uint32 长度（不含 NUL）+ path\0 + cwd\0 + args\0。
     * 请求固定发往 AMS 端口 10000。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址（port 字段会被覆盖为 10000）
     * @param[in] applicationPath 可执行文件完整路径（必填）
     * @param[in] commandLine 命令行参数（可为 nullptr，表示空）
     * @param[in] workingDirectory 工作目录（可为 nullptr，表示空）
     * @param[in] flags 标志位，见 AdsLiteStartProcessFlags；
     *                  例如 ADSLITE_STARTPROCESS_HIDDEN 在 Windows 目标隐藏窗口
     * @return 返回错误码，0 表示成功
     *
     * @note 本接口属于高级能力，默认不在示例目录中演示。
     */
    ADS_LITE_API int64_t AdsLiteStartProcess(uint16_t port,
                                             const AmsAddr *pAddr,
                                             const char *applicationPath,
                                             const char *commandLine,
                                             const char *workingDirectory,
                                             uint32_t flags);


    // =========================================================================
    // 目标注册表 API（HKLM 按名读写）
    // =========================================================================

    /**
     * @brief 读取目标设备 HKLM 下指定注册表值
     *
     * 通过系统服务口 10000 枚举子键下的值（indexGroup=200 / HKLM，
     * indexOffset 自 0xC0000000 递增），按 valueName 匹配后返回类型与数据。
     * 子键与值名由调用方传入，库内不硬编码业务路径。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址（port 字段会被覆盖为 10000）
     * @param[in] subKey HKLM 下的子键路径（不可为空）
     * @param[in] valueName 值名（不可为空）
     * @param[out] pType 值类型，见 AdsLiteRegValueType
     * @param[out] pData 数据缓冲区；length 为 0 时可为 nullptr（仅查询所需长度）
     * @param[in] length 缓冲区字节数
     * @param[out] pBytesRead 实际数据字节数（可为 nullptr）；缓冲不足时仍写入所需长度
     * @return 返回错误码，0 表示成功；缓冲不足返回 ADSERR_DEVICE_INVALIDSIZE；
     *         值不存在返回 ADSERR_DEVICE_NOTFOUND
     */
    ADS_LITE_API int64_t AdsLiteRegReadValue(uint16_t port,
                                             const AmsAddr *pAddr,
                                             const char *subKey,
                                             const char *valueName,
                                             uint32_t *pType,
                                             void *pData,
                                             uint32_t length,
                                             uint32_t *pBytesRead);

    /**
     * @brief 写入目标设备 HKLM 下指定注册表值
     *
     * 通过系统服务口 10000 发起 SyncWriteReq（indexGroup=200 / HKLM，
     * indexOffset=0）。载荷为 subKey\0 + valueName\0 + type(小端 4 字节) + data。
     * 写 REG_SZ 等字符串类型时，调用方应在 data 中包含结尾 '\0'。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备 AMS 地址（port 字段会被覆盖为 10000）
     * @param[in] subKey HKLM 下的子键路径（不可为空）
     * @param[in] valueName 值名（不可为空）
     * @param[in] type 值类型，见 AdsLiteRegValueType
     * @param[in] pData 待写入数据；length 为 0 时可为 nullptr
     * @param[in] length 数据字节数
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteRegWriteValue(uint16_t port,
                                              const AmsAddr *pAddr,
                                              const char *subKey,
                                              const char *valueName,
                                              uint32_t type,
                                              const void *pData,
                                              uint32_t length);


    // =========================================================================
    // EtherCAT Master 枚举 API
    // =========================================================================

    /**
     * @brief 枚举目标设备上的 EtherCAT Master
     *
     * 协议对齐 Beckhoff AdsLib ECatAccess::ListECatMasters / AdsTool `ecat list-masters`：
     * 对目标 IPC/Runtime 的 NetId 强制改走 AMSPORT_R0_IO (300)，
     * 索引组 0x5000：READDEVCOUNT → READDEVIDS → 按 deviceId 读 type/name/netId。
     * 缓冲语义对齐 AdsLiteDiscoverDevices。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标 IPC/Runtime AMS 地址（port 字段会被覆盖为 AMSPORT_R0_IO）
     * @param[out] pMasters 输出数组（可为 nullptr，用于仅统计）
     * @param[in] capacity pMasters 的可写项数量
     * @param[out] pCount 实际 Master 数量（必填）
     * @param[out] pBytesRequired 按全部数量计算所需字节数（可为 nullptr）
     * @return 返回错误码，0 表示成功
     *
     * @note v1 不含 slaveCount，也不提供按 deviceId 单查。
     * @note 拿到 Master 的 netId 后，可再对其发起 CoE / 其他 ECAT 相关请求。
     */
    ADS_LITE_API int64_t AdsLiteListECatMasters(uint16_t port,
                                                const AmsAddr *pAddr,
                                                AdsLiteECatMasterInfo *pMasters,
                                                uint32_t capacity,
                                                uint32_t *pCount,
                                                uint32_t *pBytesRequired);

    // =========================================================================
    // 异步操作 API
    // =========================================================================

    /**
     * @brief 异步读取数据
     *
     * 从 ADS 设备异步读取数据。函数立即返回，通过 invokeId 标识请求。
     * 使用 AdsLiteAsyncWait 等待操作完成。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组
     * @param[in] indexOffset 索引偏移
     * @param[in] length 要读取的字节数
     * @param[out] pData 读取数据的缓冲区
     * @param[out] pBytesRead 实际读取的字节数
     * @param[out] pInvokeId 异步调用 ID，用于后续等待结果
     * @return 返回错误码，0 表示请求已提交
     */
    ADS_LITE_API int64_t AdsLiteAsyncReadReq(uint16_t port,
                                             const AmsAddr *pAddr,
                                             uint32_t indexGroup,
                                             uint32_t indexOffset,
                                             uint32_t length,
                                             void *pData,
                                             uint32_t *pBytesRead,
                                             uint32_t *pInvokeId);

    /**
     * @brief 异步写入数据
     *
     * 向 ADS 设备异步写入数据。函数立即返回。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组
     * @param[in] indexOffset 索引偏移
     * @param[in] length 要写入的字节数
     * @param[in] pBuffer 要写入的数据缓冲区
     * @param[out] pInvokeId 异步调用 ID
     * @return 返回错误码，0 表示请求已提交
     */
    ADS_LITE_API int64_t AdsLiteAsyncWriteReq(uint16_t port,
                                              const AmsAddr *pAddr,
                                              uint32_t indexGroup,
                                              uint32_t indexOffset,
                                              uint32_t length,
                                              const void *pBuffer,
                                              uint32_t *pInvokeId);

    /**
     * @brief 异步读写数据
     *
     * 向 ADS 设备异步写入数据并读取响应。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组
     * @param[in] indexOffset 索引偏移
     * @param[in] readLength 要读取的字节数
     * @param[out] pReadData 读取数据的缓冲区
     * @param[in] writeLength 要写入的字节数
     * @param[in] pWriteData 要写入的数据缓冲区
     * @param[out] pBytesRead 实际读取的字节数
     * @param[out] pInvokeId 异步调用 ID
     * @return 返回错误码，0 表示请求已提交
     */
    ADS_LITE_API int64_t AdsLiteAsyncReadWriteReq(uint16_t port,
                                                  const AmsAddr *pAddr,
                                                  uint32_t indexGroup,
                                                  uint32_t indexOffset,
                                                  uint32_t readLength,
                                                  void *pReadData,
                                                  uint32_t writeLength,
                                                  const void *pWriteData,
                                                  uint32_t *pBytesRead,
                                                  uint32_t *pInvokeId);

    /**
     * @brief 等待异步操作完成
     *
     * 等待之前提交的异步操作完成。
     *
     * @param[in] port 本地端口号
     * @param[in] invokeId 异步调用 ID（由异步函数返回）
     * @param[in] timeoutMs 超时时间（毫秒）
     * @return 返回错误码，0 表示操作成功完成
     *         - ADSERR_CLIENT_SYNCTIMEOUT (0x745): 超时
     */
    ADS_LITE_API int64_t AdsLiteAsyncWait(uint16_t port, uint32_t invokeId, uint32_t timeoutMs);

    // =========================================================================
    // 设备通知 API
    // =========================================================================

    /**
     * @brief 添加设备通知
     *
     * 注册一个设备通知，当指定索引组/偏移的数据变化（或按周期）时，
     * 回调函数会被调用。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] indexGroup 索引组
     * @param[in] indexOffset 索引偏移
     * @param[in] length 样本数据长度（字节）；实际订阅长度以本参数为准，忽略 attr->cbLength
     * @param[in] attr 通知属性（传输模式、最大延迟、循环时间）
     * @param[in] callback 回调函数（签名已与 TcAdsDef 对齐：参数为非 const 指针；Windows 上为 __stdcall）
     * @param[in] hUser 用户句柄，将传递给回调函数
     * @param[out] pNotificationHandle 通知句柄，用于删除通知
     * @return 返回错误码，0 表示成功
     *
     * @note 回调在库的通知线程上执行；回调内切勿做会阻塞该线程的同步 ADS 读写。
     * @note 样本数据位于 AdsNotificationHeader::data，长度为 cbSampleSize。
     * @note 相对旧版 ADSLite，PAdsNotificationFuncEx 参数由 const 指针改为非 const，旧签名回调需改声明后才能编译。
     */
    ADS_LITE_API int64_t AdsLiteAddNotification(uint16_t port,
                                                const AmsAddr *pAddr,
                                                uint32_t indexGroup,
                                                uint32_t indexOffset,
                                                uint32_t length,
                                                const AdsNotificationAttrib *attr,
                                                PAdsNotificationFuncEx callback,
                                                uint32_t hUser,
                                                uint32_t *pNotificationHandle);

    /**
     * @brief 删除设备通知
     *
     * 注销之前注册的通知。关闭端口（AdsLitePortClose）时也会清理该端口上
     * 仍注册的通知。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] notificationHandle 通知句柄
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteDelNotification(uint16_t port,
                                                const AmsAddr *pAddr,
                                                uint32_t notificationHandle);

    // =========================================================================
    // 符号名/句柄读写 API
    // =========================================================================

    /**
     * @brief 通过变量名获取符号句柄
     *
     * 根据 PLC 变量名获取句柄，后续操作可使用此句柄。
     * 使用完毕后需要调用 AdsLiteReleaseSymbolHandle 释放句柄。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] symbolName 变量名（如 "Main.plcTask.Instance"、"GVL.bVariable"）
     * @param[out] pHandle 符号句柄
     * @return 返回错误码，0 表示成功
     *
     * @note 使用 AdsLiteReadByName 和 AdsLiteWriteByName 可以自动管理句柄
     */
    ADS_LITE_API int64_t AdsLiteGetSymbolHandle(uint16_t port,
                                                const AmsAddr *pAddr,
                                                const char *symbolName,
                                                uint32_t *pHandle);

    /**
     * @brief 释放符号句柄
     *
     * 释放之前获取的符号句柄。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] handle 符号句柄
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteReleaseSymbolHandle(uint16_t port,
                                                    const AmsAddr *pAddr,
                                                    uint32_t handle);

    /**
     * @brief 通过变量名读取数据（自动句柄管理）
     *
     * 根据变量名自动获取句柄并读取数据，函数内部自动管理句柄生命周期。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] symbolName 变量名
     * @param[out] pData 读取数据的缓冲区
     * @param[in] length 缓冲区长度（应不小于变量实际大小）
     * @param[out] pBytesRead 实际读取的字节数
     * @return 返回错误码，0 表示成功
     *
     * @code
     * // 读取一个 BOOL 变量
     * bool value;
     * uint32_t bytesRead;
     * AdsLiteReadByName(port, &addr, "GVL.bVariable", &value, sizeof(value), &bytesRead);
     *
     * // 读取一个 INT 变量
     * int16_t value;
     * uint32_t bytesRead;
     * AdsLiteReadByName(port, &addr, "GVL.nCounter", &value, sizeof(value), &bytesRead);
     * @endcode
     */
    ADS_LITE_API int64_t AdsLiteReadByName(uint16_t port,
                                           const AmsAddr *pAddr,
                                           const char *symbolName,
                                           void *pData,
                                           uint32_t length,
                                           uint32_t *pBytesRead);

    /**
     * @brief 通过变量名写入数据
     *
     * 根据变量名写入数据，自动管理句柄。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] symbolName 变量名
     * @param[in] pData 要写入的数据
     * @param[in] length 数据长度
     * @return 返回错误码，0 表示成功
     *
     * @code
     * // 写入一个 BOOL 变量
     * bool value = true;
     * AdsLiteWriteByName(port, &addr, "GVL.bVariable", &value, sizeof(value));
     * @endcode
     */
    ADS_LITE_API int64_t AdsLiteWriteByName(uint16_t port,
                                            const AmsAddr *pAddr,
                                            const char *symbolName,
                                            const void *pData,
                                            uint32_t length);

    /**
     * @brief 通过句柄读取数据
     *
     * 使用已获取的句柄读取数据。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] handle 符号句柄
     * @param[out] pData 读取数据的缓冲区
     * @param[in] length 缓冲区长度
     * @param[out] pBytesRead 实际读取的字节数
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteReadByHandle(uint16_t port,
                                             const AmsAddr *pAddr,
                                             uint32_t handle,
                                             void *pData,
                                             uint32_t length,
                                             uint32_t *pBytesRead);

    /**
     * @brief 通过句柄写入数据
     *
     * 使用已获取的句柄写入数据。
     *
     * @param[in] port 本地端口号
     * @param[in] pAddr 目标设备的 AMS 地址
     * @param[in] handle 符号句柄
     * @param[in] pData 要写入的数据
     * @param[in] length 数据长度
     * @return 返回错误码，0 表示成功
     */
    ADS_LITE_API int64_t AdsLiteWriteByHandle(uint16_t port,
                                              const AmsAddr *pAddr,
                                              uint32_t handle,
                                              const void *pData,
                                              uint32_t length);

#ifdef __cplusplus
}
#endif

#endif // ADS_LITE_API_H
