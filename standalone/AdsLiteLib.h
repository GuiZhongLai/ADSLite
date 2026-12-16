#pragma once

#include "AdsLiteDef.h"
#include "Frame.h"

#include <cstdint>
#include <string>

long AdsPortCloseEx(uint16_t port);

uint16_t AdsPortOpenEx();

long AdsGetLocalAddressEx(uint16_t port, AmsAddr *pAddr);

long AdsSyncSetTimeoutEx(uint16_t port, uint32_t timeout);

long AdsSyncGetTimeoutEx(uint16_t port, uint32_t *pTimeout);

long AdsSyncReadReqEx2(uint16_t port, const AmsAddr *pAddr, uint32_t indexGroup, uint32_t indexOffset, uint32_t length, void *pData, uint32_t *pBytesRead);

long AdsSyncWriteReqEx2(uint16_t port, const AmsAddr *pAddr, uint32_t indexGroup, uint32_t indexOffset, uint32_t length, const void *pBuffer);

long AdsSyncReadStateReqEx(uint16_t port, const AmsAddr *pAddr, uint16_t *pAdsState, uint16_t *pDeviceState);

long AdsSyncWriteControlReqEx(uint16_t port, const AmsAddr *pAddr, uint16_t adsState, uint16_t deviceState, uint32_t length, const void *pData);

long AdsSyncReadWriteReqEx2(uint16_t port, const AmsAddr *pAddr,
                            uint32_t indexGroup,
                            uint32_t indexOffset,
                            uint32_t readLength,
                            void *pReadData,
                            uint32_t writeLength,
                            const void *pWriteData,
                            uint32_t *pBytesRead);

long AdsSyncAddDeviceNotificationReqEx(uint16_t port,
                                       const AmsAddr *pAddr,
                                       uint32_t indexGroup,
                                       uint32_t indexOffset,
                                       uint32_t length,
                                       const AdsNotificationAttrib *pAttrib,
                                       PAdsNotificationFuncEx pFunc,
                                       uint32_t hUser,
                                       uint32_t *pNotification);

long AdsSyncDelDeviceNotificationReqEx(uint16_t port,
                                       const AmsAddr *pAddr,
                                       uint32_t hNotification);

#if defined(ADSLITE_TEST_BUILD)
/** 测试辅助：standalone 连接上 (port, dest) 是否仍有 notification dispatcher。 */
bool AdsLiteDebugHasNotifyDispatcher(uint16_t port, const AmsAddr *pAddr);
#endif

long AddLocalRoute(AmsNetId ams, const char *ip);

void DeleteLocalRoute(AmsNetId ams);

void SetLocalAddress(AmsNetId ams);

long AddRemoteRoute(const std::string &remote,
                    AmsNetId destNetId,
                    const std::string &destAddr,
                    const std::string &routeName,
                    const std::string &remoteUsername,
                    const std::string &remotePassword);

long GetRemoteAddress(const std::string &remote, AmsNetId &netId);

/** NULL 回退为 Administrator；非 NULL（含空串 ""）原样使用。 */
std::string AdsLiteResolveRouteUsername(const char *username);

/** NULL 回退为 1；非 NULL（含空串 ""）原样使用。 */
std::string AdsLiteResolveRoutePassword(const char *password);

/**
 * 构造 UDP AddRemoteRoute 请求体（不含 cookie/invoke/service 头），供无 PLC 单测校验凭证标签。
 * 布局：AmsAddr + tagCount + tags（ROUTENAME/NETID/USERNAME/PASSWORD/COMPUTERNAME）。
 */
void AdsLiteBuildAddRemoteRouteRequest(Frame &out,
                                       AmsNetId destNetId,
                                       const std::string &destAddr,
                                       const std::string &routeName,
                                       const std::string &remoteUsername,
                                       const std::string &remotePassword);