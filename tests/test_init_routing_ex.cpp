#include "AdsLiteAPI.h"
#include "backend/TwinCATBackend.h"
#include "standalone/AdsLiteLib.h"
#include "standalone/AmsNetId.h"
#include "standalone/Frame.h"
#include "standalone/wrap_endian.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void ExpectTrue(bool cond, const char *msg)
    {
        if (!cond)
        {
            std::cerr << "FAIL: " << msg << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void ExpectEq(const std::string &actual, const std::string &expected, const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " actual=\"" << actual << "\" expected=\"" << expected << "\"\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    bool FindUdpStringTag(const uint8_t *data, size_t length, uint16_t wantTag, std::string &out)
    {
        if (length < sizeof(AmsAddr) + sizeof(uint32_t))
        {
            return false;
        }

        size_t offset = sizeof(AmsAddr);
        const uint32_t tagCount = bhf::ads::letoh<uint32_t>(data + offset);
        offset += sizeof(uint32_t);

        for (uint32_t i = 0; i < tagCount; ++i)
        {
            if (offset + sizeof(uint16_t) * 2 > length)
            {
                return false;
            }
            const uint16_t tag = bhf::ads::letoh<uint16_t>(data + offset);
            offset += sizeof(uint16_t);
            const uint16_t len = bhf::ads::letoh<uint16_t>(data + offset);
            offset += sizeof(uint16_t);
            if (offset + len > length)
            {
                return false;
            }
            if (tag == wantTag)
            {
                if (len == 0)
                {
                    out.clear();
                    return true;
                }
                // UDP 字符串标签带尾随 '\0'
                const size_t strLen = (data[offset + len - 1] == '\0') ? static_cast<size_t>(len - 1) : len;
                out.assign(reinterpret_cast<const char *>(data + offset), strLen);
                return true;
            }
            offset += len;
        }
        return false;
    }

    enum UdpTag : uint16_t
    {
        PASSWORD = 2,
        USERNAME = 13,
    };

    void TestCredentialDefaults()
    {
        ExpectEq(AdsLiteResolveRouteUsername(nullptr), "Administrator", "NULL username -> Administrator");
        ExpectEq(AdsLiteResolveRoutePassword(nullptr), "1", "NULL password -> 1");
        ExpectEq(AdsLiteResolveRouteUsername(""), "", "empty username kept as empty");
        ExpectEq(AdsLiteResolveRoutePassword(""), "", "empty password kept as empty");
        ExpectEq(AdsLiteResolveRouteUsername("CustomUser"), "CustomUser", "custom username kept");
        ExpectEq(AdsLiteResolveRoutePassword("s3cret"), "s3cret", "custom password kept");
    }

    void TestAddRemoteRouteRequestCredentials()
    {
        const AmsNetId netId = AmsNetIdHelper::create("192.168.1.10.1.1");
        Frame frame{256};

        AdsLiteBuildAddRemoteRouteRequest(frame,
                                          netId,
                                          "192.168.1.10",
                                          "RouteName",
                                          AdsLiteResolveRouteUsername(nullptr),
                                          AdsLiteResolveRoutePassword(nullptr));

        std::string user;
        std::string pass;
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), USERNAME, user), "default request has USERNAME tag");
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), PASSWORD, pass), "default request has PASSWORD tag");
        ExpectEq(user, "Administrator", "AdsLiteInitRouting default username in request");
        ExpectEq(pass, "1", "AdsLiteInitRouting default password in request");

        AdsLiteBuildAddRemoteRouteRequest(frame,
                                          netId,
                                          "192.168.1.10",
                                          "RouteName",
                                          AdsLiteResolveRouteUsername("PlantUser"),
                                          AdsLiteResolveRoutePassword("PlantPass"));
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), USERNAME, user), "custom request has USERNAME tag");
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), PASSWORD, pass), "custom request has PASSWORD tag");
        ExpectEq(user, "PlantUser", "Ex custom username in standalone add-route request");
        ExpectEq(pass, "PlantPass", "Ex custom password in standalone add-route request");

        AdsLiteBuildAddRemoteRouteRequest(frame,
                                          netId,
                                          "192.168.1.10",
                                          "RouteName",
                                          AdsLiteResolveRouteUsername(""),
                                          AdsLiteResolveRoutePassword(""));
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), USERNAME, user), "empty-string request has USERNAME tag");
        ExpectTrue(FindUdpStringTag(frame.data(), frame.size(), PASSWORD, pass), "empty-string request has PASSWORD tag");
        ExpectEq(user, "", "empty username sent as empty, not default");
        ExpectEq(pass, "", "empty password sent as empty, not default");
    }

    void TestTwinCATIgnoresCredentials()
    {
        TwinCATBackend backend;
        AmsNetId ams1{};
        AmsNetId ams2{};

        // 无真实 PLC：两者都应走同一解析路径并忽略凭证；失败码应一致。
        const int64_t withoutCreds = backend.InitRouting("127.0.0.1", &ams1);
        const int64_t withCreds = backend.InitRoutingEx("127.0.0.1", &ams2, "ShouldBeIgnored", "AlsoIgnored");
        ExpectTrue(withoutCreds == withCreds,
                   "TwinCAT InitRoutingEx ignores credentials (same result as InitRouting)");
        ExpectTrue(withoutCreds != 0, "offline TwinCAT InitRouting expected to fail without PLC");
    }

    void TestPublicApiSymbols()
    {
        // 确认导出符号可链接；不触达真实设备。
        AmsNetId ams{};
        const int64_t retNull = AdsLiteInitRoutingEx(nullptr, &ams, "u", "p");
        ExpectTrue(retNull == ADSERR_CLIENT_INVALIDPARM, "AdsLiteInitRoutingEx rejects NULL addr");
        const int64_t retNullAms = AdsLiteInitRoutingEx("127.0.0.1", nullptr, nullptr, nullptr);
        ExpectTrue(retNullAms == ADSERR_CLIENT_INVALIDPARM, "AdsLiteInitRoutingEx rejects NULL ams");
        ExpectTrue(AdsLiteInitRouting(nullptr, &ams) == ADSERR_CLIENT_INVALIDPARM,
                   "AdsLiteInitRouting still rejects NULL addr (unchanged API)");
    }
}

int main()
{
    TestCredentialDefaults();
    TestAddRemoteRouteRequestCredentials();
    TestTwinCATIgnoresCredentials();
    TestPublicApiSymbols();

    if (g_failures != 0)
    {
        std::cerr << g_failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All tests passed\n";
    return 0;
}
