#define NOMINMAX
#include "AdsLiteLib.h"
#include "AmsRouter.h"
#include "Log.h"
#include "wrap_endian.h"

#include <limits>
#include <cstring>
#include <exception>
#include <memory>
#include <new>

static AmsRouter &GetRouter()
{
    static AmsRouter router;
    return router;
}

static bool PrependUdpLenTagId(Frame &frame, const uint16_t length, const uint16_t tagId)
{
    frame.prepend(bhf::ads::htole(length));
    frame.prepend(bhf::ads::htole(tagId));
    return true;
}

static bool PrependUdpTag(Frame &frame, const std::string &value, const uint16_t tagId)
{
    if (value.length() + 1 > std::numeric_limits<uint16_t>::max())
    {
        LOG_WARN(__FUNCTION__ << "(): value is too long, skipping tagId (" << std::dec << tagId << ")\n");
        return false;
    }
    const auto length = static_cast<uint16_t>(value.length() + 1);
    frame.prepend(value.data(), length);
    return PrependUdpLenTagId(frame, length, tagId);
}

static bool PrependUdpTag(Frame &frame, const AmsNetId &value, const uint16_t tagId)
{
    const uint16_t length = sizeof(value);
    frame.prepend(&value, length);
    return PrependUdpLenTagId(frame, length, tagId);
}

enum UdpTag : uint16_t
{
    PASSWORD = 2,
    COMPUTERNAME = 5,
    NETID = 7,
    ROUTENAME = 12,
    USERNAME = 13,
};

enum UdpServiceId : uint32_t
{
    SERVERINFO = 1,
    ADDROUTE = 6,
    RESPONSE = 0x80000000,
};

static constexpr uint32_t kUdpCookie = 0x71146603;

static long SendRecv(const std::string &remote, Frame &f, const uint32_t serviceId)
{
    f.prepend(bhf::ads::htole(serviceId));

    static const uint32_t invokeId = 0;
    f.prepend(bhf::ads::htole(invokeId));

    f.prepend(bhf::ads::htole(kUdpCookie));

    const auto addresses = bhf::ads::GetListOfAddresses(remote, "48899");
    UdpSocket s{addresses.get()};
    s.write(f);
    f.reset();

    static constexpr auto headerLength = sizeof(serviceId) + sizeof(invokeId) + sizeof(kUdpCookie);
    timeval timeout{3, 0};

    SocketError sockErr = SocketError::None;
    s.read(f, &timeout, sockErr);
    if (sockErr == SocketError::Timeout)
    {
        return ADSERR_CLIENT_SYNCTIMEOUT;
    }
    if (sockErr != SocketError::None)
    {
        return ADSERR_CLIENT_ERROR;
    }

    if (headerLength > f.capacity())
    {
        LOG_ERROR(__FUNCTION__ << "(): frame too short to be AMS response '0x" << std::hex << f.capacity() << "'\n");
        return ADSERR_DEVICE_INVALIDSIZE;
    }

    const auto cookie = f.pop_letoh<uint32_t>();
    if (kUdpCookie != cookie)
    {
        LOG_ERROR(__FUNCTION__ << "(): response contains invalid cookie '" << cookie << "'\n");
        return ADSERR_DEVICE_INVALIDDATA;
    }
    const auto invoke = f.pop_letoh<uint32_t>();
    if (invokeId != invoke)
    {
        LOG_ERROR(__FUNCTION__ << "(): response contains invalid invokeId '" << invoke << "'\n");
        return ADSERR_DEVICE_INVALIDDATA;
    }
    const auto service = f.pop_letoh<uint32_t>();
    if ((UdpServiceId::RESPONSE | serviceId) != service)
    {
        LOG_ERROR(__FUNCTION__ << "(): response contains invalid serviceId '" << std::hex << service << "'\n");
        return ADSERR_DEVICE_INVALIDDATA;
    }
    return 0;
}

#define ASSERT_PORT(port)                       \
    do                                          \
    {                                           \
        if ((port) <= 0 || (port) > UINT16_MAX) \
        {                                       \
            return ADSERR_CLIENT_PORTNOTOPEN;   \
        }                                       \
    } while (false)

#define ASSERT_PORT_AND_AMSADDR(port, pAddr) \
    do                                       \
    {                                        \
        ASSERT_PORT(port);                   \
        if (!(pAddr))                        \
        {                                    \
            return ADSERR_CLIENT_NOAMSADDR;  \
        }                                    \
    } while (false)

namespace
{
/**
 * C API 边界：异常不得传出。
 * bad_alloc -> GLOBALERR_NO_MEMORY，其余异常 -> GLOBALERR_TARGET_PORT
 * （与 AddLocalRoute 对 runtime_error 的映射一致，并覆盖全部 std::exception）。
 */
template <typename Fn>
long CallAndMapException(Fn &&fn)
{
    try
    {
        return fn();
    }
    catch (const std::bad_alloc &)
    {
        return GLOBALERR_NO_MEMORY;
    }
    catch (const std::exception &)
    {
        return GLOBALERR_TARGET_PORT;
    }
    catch (...)
    {
        return GLOBALERR_TARGET_PORT;
    }
}
} // namespace

long AdsPortCloseEx(uint16_t port)
{
    ASSERT_PORT(port);
    return GetRouter().ClosePort(port);
}

uint16_t AdsPortOpenEx()
{
    return GetRouter().OpenPort();
}

long AdsGetLocalAddressEx(uint16_t port, AmsAddr *pAddr)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    return GetRouter().GetLocalAddress(port, pAddr);
}

long AdsSyncSetTimeoutEx(uint16_t port, uint32_t timeout)
{
    ASSERT_PORT(port);
    return CallAndMapException([&]() -> long
                               { return GetRouter().SetTimeout(port, timeout); });
}

long AdsSyncGetTimeoutEx(uint16_t port, uint32_t *pTimeout)
{
    ASSERT_PORT(port);
    if (!pTimeout)
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }
    return CallAndMapException([&]() -> long
                               { return GetRouter().GetTimeout(port, *pTimeout); });
}

long AdsSyncReadReqEx2(uint16_t port, const AmsAddr *pAddr, uint32_t indexGroup, uint32_t indexOffset, uint32_t length, void *pData, uint32_t *pBytesRead)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    if (!pData)
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }

    return CallAndMapException([&]() -> long
                               {
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::READ,
                                       true,
                                       length,
                                       pData,
                                       pBytesRead,
                                       sizeof(AoERequestHeader)};
                                   request.frame.prepend(AoERequestHeader{
                                       indexGroup,
                                       indexOffset,
                                       length});
                                   return GetRouter().AdsRequest(request);
                               });
}

long AdsSyncWriteReqEx2(uint16_t port, const AmsAddr *pAddr, uint32_t indexGroup, uint32_t indexOffset, uint32_t length, const void *pBuffer)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    if (!pBuffer)
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }

    return CallAndMapException([&]() -> long
                               {
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::WRITE,
                                       false,
                                       0,
                                       nullptr,
                                       nullptr,
                                       sizeof(AoERequestHeader) + length,
                                   };
                                   request.frame.prepend(pBuffer, length);
                                   request.frame.prepend<AoERequestHeader>({indexGroup,
                                                                            indexOffset,
                                                                            length});
                                   return GetRouter().AdsRequest(request);
                               });
}

long AdsSyncReadStateReqEx(uint16_t port, const AmsAddr *pAddr, uint16_t *pAdsState, uint16_t *pDeviceState)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    if (!pAdsState || !pDeviceState)
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }

    return CallAndMapException([&]() -> long
                               {
                                   uint16_t buffer[2];
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::READ_STATE,
                                       true,
                                       sizeof(buffer),
                                       buffer};
                                   const auto status = GetRouter().AdsRequest(request);
                                   if (!status)
                                   {
                                       *pAdsState = bhf::ads::letoh(buffer[0]);
                                       *pDeviceState = bhf::ads::letoh(buffer[1]);
                                   }
                                   return status;
                               });
}

long AdsSyncWriteControlReqEx(uint16_t port, const AmsAddr *pAddr, uint16_t adsState, uint16_t deviceState, uint32_t length, const void *pData)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    return CallAndMapException([&]() -> long
                               {
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::WRITE_CONTROL,
                                       false,
                                       0, nullptr, nullptr,
                                       sizeof(AdsWriteCtrlRequest) + length};
                                   request.frame.prepend(pData, length);
                                   request.frame.prepend<AdsWriteCtrlRequest>({adsState,
                                                                               deviceState,
                                                                               length});
                                   return GetRouter().AdsRequest(request);
                               });
}

long AdsSyncReadWriteReqEx2(uint16_t port,
                            const AmsAddr *pAddr,
                            uint32_t indexGroup,
                            uint32_t indexOffset,
                            uint32_t readLength,
                            void *pReadData,
                            uint32_t writeLength,
                            const void *pWriteData,
                            uint32_t *pBytesRead)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    if ((readLength && !pReadData) || (writeLength && !pWriteData))
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }

    return CallAndMapException([&]() -> long
                               {
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::READ_WRITE,
                                       readLength != 0,
                                       readLength,
                                       pReadData,
                                       pBytesRead,
                                       sizeof(AoEReadWriteReqHeader) + writeLength};
                                   request.frame.prepend(pWriteData, writeLength);
                                   request.frame.prepend(AoEReadWriteReqHeader{
                                       indexGroup,
                                       indexOffset,
                                       readLength,
                                       writeLength});
                                   return GetRouter().AdsRequest(request);
                               });
}

long AdsSyncAddDeviceNotificationReqEx(uint16_t port,
                                       const AmsAddr *pAddr,
                                       uint32_t indexGroup,
                                       uint32_t indexOffset,
                                       uint32_t length,
                                       const AdsNotificationAttrib *pAttrib,
                                       PAdsNotificationFuncEx pFunc,
                                       uint32_t hUser,
                                       uint32_t *pNotification)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    if (!pAttrib || !pFunc || !pNotification)
    {
        return ADSERR_CLIENT_INVALIDPARM;
    }

    return CallAndMapException([&]() -> long
                               {
                                   uint8_t buffer[sizeof(*pNotification)] = {};
                                   uint32_t bytesRead = 0;
                                   AmsRequest request{
                                       *pAddr,
                                       port,
                                       AoEHeader::ADD_DEVICE_NOTIFICATION,
                                       false,
                                       sizeof(buffer),
                                       buffer,
                                       &bytesRead,
                                       sizeof(AdsAddDeviceNotificationRequest)};
                                   request.frame.prepend(AdsAddDeviceNotificationRequest{
                                       indexGroup,
                                       indexOffset,
                                       length,
                                       static_cast<uint32_t>(pAttrib->nTransMode),
                                       pAttrib->nMaxDelay,
                                       pAttrib->nCycleTime});
                                   auto notify = std::make_shared<Notification>(
                                       pFunc, hUser, length, *pAddr, port);
                                   return GetRouter().AddNotification(request, pNotification, notify);
                               });
}

long AdsSyncDelDeviceNotificationReqEx(uint16_t port,
                                       const AmsAddr *pAddr,
                                       uint32_t hNotification)
{
    ASSERT_PORT_AND_AMSADDR(port, pAddr);
    return CallAndMapException([&]() -> long
                               { return GetRouter().DelNotification(port, pAddr, hNotification); });
}

#if defined(ADSLITE_TEST_BUILD)
bool AdsLiteDebugHasNotifyDispatcher(uint16_t port, const AmsAddr *pAddr)
{
    if (!pAddr || port == 0)
    {
        return false;
    }
    const auto conn = GetRouter().GetConnection(pAddr->netId);
    if (!conn)
    {
        return false;
    }
    return conn->HasNotifyDispatcher(port, *pAddr);
}
#endif

long AddLocalRoute(AmsNetId ams, const char *ip)
{
    return CallAndMapException([&]() -> long
                               { return GetRouter().AddRoute(ams, ip); });
}

void DeleteLocalRoute(AmsNetId ams)
{
    GetRouter().DelRoute(ams);
}

void SetLocalAddress(AmsNetId ams)
{
    GetRouter().SetLocalAddress(ams);
}

std::string AdsLiteResolveRouteUsername(const char *username)
{
    return username ? std::string(username) : std::string("Administrator");
}

std::string AdsLiteResolveRoutePassword(const char *password)
{
    return password ? std::string(password) : std::string("1");
}

void AdsLiteBuildAddRemoteRouteRequest(Frame &out,
                                       AmsNetId destNetId,
                                       const std::string &destAddr,
                                       const std::string &routeName,
                                       const std::string &remoteUsername,
                                       const std::string &remotePassword)
{
    out.clear();
    uint32_t tagCount = 0;
    tagCount += PrependUdpTag(out, destAddr, UdpTag::COMPUTERNAME);
    tagCount += PrependUdpTag(out, remotePassword, UdpTag::PASSWORD);
    tagCount += PrependUdpTag(out, remoteUsername, UdpTag::USERNAME);
    tagCount += PrependUdpTag(out, destNetId, UdpTag::NETID);
    tagCount += PrependUdpTag(out, routeName.empty() ? destAddr : routeName, UdpTag::ROUTENAME);
    out.prepend(bhf::ads::htole(tagCount));

    const auto myAddr = AmsAddr{destNetId, 0};
    out.prepend(&myAddr, sizeof(myAddr));
}

long AddRemoteRoute(const std::string &remote,
                    AmsNetId destNetId,
                    const std::string &destAddr,
                    const std::string &routeName,
                    const std::string &remoteUsername,
                    const std::string &remotePassword)
{
    // 凭证仅用于本次注册请求，不写入日志、不长期保存在库内。
    Frame f{256};
    AdsLiteBuildAddRemoteRouteRequest(f, destNetId, destAddr, routeName, remoteUsername, remotePassword);

    const auto status = SendRecv(remote, f, UdpServiceId::ADDROUTE);
    if (status)
    {
        LOG_WARN("AddRemoteRoute SendRecv failed ret=0x" << std::hex << status << std::dec);
        return status;
    }

    // 至少有AmsAddr和count字段
    if (sizeof(AmsAddr) + sizeof(uint32_t) > f.capacity())
    {
        LOG_ERROR(__FUNCTION__ << "(): frame too short to be AMS response '0x" << std::hex << f.capacity() << "'\n");
        return ADSERR_DEVICE_INVALIDSIZE;
    }

    // 忽略AmsAddr作为响应
    f.remove(sizeof(AmsAddr));

    // 处理UDP发现标签
    auto count = f.pop_letoh<uint32_t>();
    while (count--)
    {
        uint16_t tag;
        uint16_t len;
        if (sizeof(tag) + sizeof(len) > f.capacity())
        {
            LOG_ERROR(__FUNCTION__ << "(): frame too short to be AMS response '0x" << std::hex << f.capacity() << "'\n");
            return ADSERR_DEVICE_INVALIDSIZE;
        }

        tag = f.pop_letoh<uint16_t>();
        len = f.pop_letoh<uint16_t>();
        if (1 != tag)
        {
            LOG_WARN(__FUNCTION__ << "(): response contains tagId '0x" << std::hex << tag << "' -> ignoring\n");
            f.remove(len);
            continue;
        }
        if (sizeof(uint32_t) != len)
        {
            LOG_ERROR(__FUNCTION__ << "(): response contains invalid tag length '" << std::hex << len << "'\n");
            return ADSERR_DEVICE_INVALIDSIZE;
        }
        return f.pop_letoh<uint32_t>();
    }
    return ADSERR_DEVICE_INVALIDDATA;
}

long GetRemoteAddress(const std::string &remote, AmsNetId &netId)
{
    Frame f{128};

    const uint32_t tagCount = 0;
    f.prepend(bhf::ads::htole(tagCount));

    const auto myAddr = AmsAddr{{}, 0};
    f.prepend(&myAddr, sizeof(myAddr));

    const auto status = SendRecv(remote, f, UdpServiceId::SERVERINFO);
    if (status)
    {
        return status;
    }

    // 至少有AmsAddr
    if (sizeof(netId) > f.capacity())
    {
        LOG_ERROR(__FUNCTION__ << "(): frame too short to be AMS response '0x" << std::hex << f.capacity() << "'\n");
        return ADSERR_DEVICE_INVALIDSIZE;
    }
    memcpy(&netId, f.data(), sizeof(netId));
    return 0;
}

long AdsLiteStandaloneGetRemoteAddress(const std::string &remote, AmsNetId &netId)
{
    return GetRemoteAddress(remote, netId);
}
