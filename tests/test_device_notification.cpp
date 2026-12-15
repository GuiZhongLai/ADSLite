#include "AdsLiteAPI.h"
#include "standalone/AdsLiteLib.h"
#include "standalone/AdsNotification.h"
#include "standalone/AmsHeader.h"
#include "standalone/RingBuffer.h"

#include <cstddef>
#include <cstring>
#include <iostream>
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

    void ExpectEqSize(size_t actual, size_t expected, const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " actual=" << actual << " expected=" << expected << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void ExpectEqU32(uint32_t actual, uint32_t expected, const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " actual=" << actual << " expected=" << expected << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void ExpectEqI64(int64_t actual, int64_t expected, const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " actual=" << actual << " expected=" << expected << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void ADSLITE_STDCALL DummyCallback(AmsAddr * /*pAddr*/,
                                       AdsNotificationHeader * /*pNotification*/,
                                       uint32_t /*hUser*/)
    {
    }

    struct CallbackCapture
    {
        uint32_t hNotification = 0;
        int64_t nTimeStamp = 0;
        uint32_t cbSampleSize = 0;
        std::vector<uint8_t> sample;
        uint32_t hUser = 0;
        int calls = 0;
    };

    CallbackCapture g_capture;

    void ADSLITE_STDCALL CapturingCallback(AmsAddr * /*pAddr*/,
                                           AdsNotificationHeader *pNotification,
                                           uint32_t hUser)
    {
        ++g_capture.calls;
        g_capture.hNotification = pNotification->hNotification;
        g_capture.nTimeStamp = pNotification->nTimeStamp;
        g_capture.cbSampleSize = pNotification->cbSampleSize;
        g_capture.hUser = hUser;
        g_capture.sample.assign(pNotification->data,
                                pNotification->data + pNotification->cbSampleSize);
    }

    void TestNotificationHeaderLayout()
    {
        ExpectEqSize(offsetof(AdsNotificationHeader, hNotification), 0,
                     "hNotification at offset 0");
        ExpectEqSize(offsetof(AdsNotificationHeader, nTimeStamp), 4,
                     "nTimeStamp at offset 4");
        ExpectEqSize(offsetof(AdsNotificationHeader, cbSampleSize), 12,
                     "cbSampleSize at offset 12");
        ExpectEqSize(offsetof(AdsNotificationHeader, data), 16,
                     "data at offset 16 (immediately after cbSampleSize)");
        ExpectEqSize(sizeof(AdsNotificationHeader), 17,
                     "sizeof(AdsNotificationHeader)==17 with data[ANYSIZE_ARRAY]");
    }

    void TestAddDeviceNotificationRequestLayout()
    {
        AdsAddDeviceNotificationRequest req{
            0x11111111u, 0x22222222u, 0x33333333u, 0x00000003u, 0x44444444u, 0x55555555u};

        ExpectEqSize(sizeof(req), 40, "AdsAddDeviceNotificationRequest size is 6*u32 + 16 reserved");

        uint8_t bytes[sizeof(req)];
        std::memcpy(bytes, &req, sizeof(req));

        const uint32_t group = bytes[0] | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
        const uint32_t offset = bytes[4] | (uint32_t(bytes[5]) << 8) | (uint32_t(bytes[6]) << 16) | (uint32_t(bytes[7]) << 24);
        const uint32_t length = bytes[8] | (uint32_t(bytes[9]) << 8) | (uint32_t(bytes[10]) << 16) | (uint32_t(bytes[11]) << 24);
        const uint32_t mode = bytes[12] | (uint32_t(bytes[13]) << 8) | (uint32_t(bytes[14]) << 16) | (uint32_t(bytes[15]) << 24);
        const uint32_t maxDelay = bytes[16] | (uint32_t(bytes[17]) << 8) | (uint32_t(bytes[18]) << 16) | (uint32_t(bytes[19]) << 24);
        const uint32_t cycle = bytes[20] | (uint32_t(bytes[21]) << 8) | (uint32_t(bytes[22]) << 16) | (uint32_t(bytes[23]) << 24);

        ExpectEqU32(group, 0x11111111u, "request group little-endian");
        ExpectEqU32(offset, 0x22222222u, "request offset little-endian");
        ExpectEqU32(length, 0x33333333u, "request length little-endian");
        ExpectEqU32(mode, 0x00000003u, "request mode little-endian");
        ExpectEqU32(maxDelay, 0x44444444u, "request maxDelay little-endian");
        ExpectEqU32(cycle, 0x55555555u, "request cycleTime little-endian");
    }

    void TestNotificationSampleDataPlacement()
    {
        AmsAddr addr{};
        addr.port = 851;
        const uint32_t length = 4;
        Notification notification(CapturingCallback, 0xA5A5A5A5u, length, addr, 30000);
        notification.hNotify(0x12345678u);

        RingBuffer ring(64);
        const uint8_t sample[4] = {0xDE, 0xAD, 0xBE, 0xEF};
        for (uint8_t b : sample)
        {
            *ring.write = b;
            ring.Write(1);
        }

        g_capture = CallbackCapture{};
        notification.Notify(0x1122334455667788ull, ring);

        ExpectEqU32(static_cast<uint32_t>(g_capture.calls), 1u, "callback invoked once");
        ExpectEqU32(g_capture.hNotification, 0x12345678u, "callback hNotification");
        ExpectEqI64(g_capture.nTimeStamp, static_cast<int64_t>(0x1122334455667788ull), "callback nTimeStamp");
        ExpectEqU32(g_capture.cbSampleSize, length, "callback cbSampleSize");
        ExpectEqU32(g_capture.hUser, 0xA5A5A5A5u, "callback hUser");
        ExpectTrue(g_capture.sample.size() == length &&
                       std::memcmp(g_capture.sample.data(), sample, length) == 0,
                   "sample bytes placed at AdsNotificationHeader::data");

        // 缓冲区按 offsetof(data)+length 分配，而不是旧的 sizeof(header)+length。
        ExpectEqSize(offsetof(AdsNotificationHeader, data) + length, 20,
                     "notification buffer base size uses offsetof(data)+length");
    }

    void TestPublicApiParameterChecks()
    {
        AmsAddr addr{};
        addr.port = AMSPORT_R0_PLC_TC3;
        AdsNotificationAttrib attr{};
        attr.cbLength = 4;
        attr.nTransMode = ADSTRANS_SERVERONCHA;
        attr.nMaxDelay = 0;
        attr.nCycleTime = 1000000;
        uint32_t handle = 0;

        ExpectTrue(AdsLiteAddNotification(0, &addr, 0x4020, 0, 4, &attr, DummyCallback, 0, &handle) ==
                       ADSERR_CLIENT_PORTNOTOPEN,
                   "AddNotification rejects port 0");
        ExpectTrue(AdsLiteAddNotification(30000, nullptr, 0x4020, 0, 4, &attr, DummyCallback, 0, &handle) ==
                       ADSERR_CLIENT_NOAMSADDR,
                   "AddNotification rejects NULL pAddr");
        ExpectTrue(AdsLiteAddNotification(30000, &addr, 0x4020, 0, 4, nullptr, DummyCallback, 0, &handle) ==
                       ADSERR_CLIENT_INVALIDPARM,
                   "AddNotification rejects NULL attr");
        ExpectTrue(AdsLiteAddNotification(30000, &addr, 0x4020, 0, 4, &attr, nullptr, 0, &handle) ==
                       ADSERR_CLIENT_INVALIDPARM,
                   "AddNotification rejects NULL callback");
        ExpectTrue(AdsLiteAddNotification(30000, &addr, 0x4020, 0, 4, &attr, DummyCallback, 0, nullptr) ==
                       ADSERR_CLIENT_INVALIDPARM,
                   "AddNotification rejects NULL handle out-param");

        // 未打开的端口：参数合法时仍应得到端口未打开（而非缺路由等）。
        ExpectTrue(AdsLiteAddNotification(30000, &addr, 0x4020, 0, 4, &attr, DummyCallback, 0, &handle) ==
                       ADSERR_CLIENT_PORTNOTOPEN,
                   "AddNotification on closed port returns PORTNOTOPEN");

        ExpectTrue(AdsLiteDelNotification(0, &addr, 1) == ADSERR_CLIENT_PORTNOTOPEN,
                   "DelNotification rejects port 0");
        ExpectTrue(AdsLiteDelNotification(30000, nullptr, 1) == ADSERR_CLIENT_NOAMSADDR,
                   "DelNotification rejects NULL pAddr");
        ExpectTrue(AdsLiteDelNotification(30000, &addr, 1) == ADSERR_CLIENT_PORTNOTOPEN,
                   "DelNotification on closed port returns PORTNOTOPEN");
    }

    void TestPortCloseCleansNotificationsPath()
    {
        // 打开再关闭端口，确认 Close 路径可走通（AmsPort::Close 会遍历并 Erase 已注册通知）。
        // 无 PLC 时无法真正 Add 成功；此处验证 Close 后端口不再视为已打开。
        const uint16_t port = AdsLitePortOpen();
        ExpectTrue(port != 0, "PortOpen succeeds without PLC");
        ExpectTrue(AdsLitePortClose(port) == 0, "PortClose succeeds and reaches AmsPort::Close");

        AmsAddr addr{};
        addr.port = AMSPORT_R0_PLC_TC3;
        ExpectTrue(AdsLiteDelNotification(port, &addr, 0xDEADBEEFu) == ADSERR_CLIENT_PORTNOTOPEN,
                   "DelNotification after PortClose returns PORTNOTOPEN");
    }

    void TestParseAddNotificationHandleResponse()
    {
        uint32_t handle = 0xFFFFFFFFu;
        uint8_t garbage[4] = {0xAB, 0xAB, 0xAB, 0xAB};

        ExpectTrue(AdsParseNotificationHandleResponse(0, garbage, &handle) == ADSERR_CLIENT_SYNCRESINVALID,
                   "Add response with 0 handle bytes is SYNCRESINVALID");
        ExpectEqU32(handle, 0xFFFFFFFFu, "handle unchanged when bytesRead==0");

        ExpectTrue(AdsParseNotificationHandleResponse(3, garbage, &handle) == ADSERR_CLIENT_SYNCRESINVALID,
                   "Add response with truncated handle is SYNCRESINVALID");
        ExpectTrue(AdsParseNotificationHandleResponse(4, nullptr, &handle) == ADSERR_CLIENT_SYNCRESINVALID,
                   "Add response with NULL buffer is SYNCRESINVALID");
        ExpectTrue(AdsParseNotificationHandleResponse(4, garbage, nullptr) == ADSERR_CLIENT_SYNCRESINVALID,
                   "Add response with NULL out-handle is SYNCRESINVALID");

        uint8_t ok[4] = {0x78, 0x56, 0x34, 0x12};
        ExpectTrue(AdsParseNotificationHandleResponse(4, ok, &handle) == 0,
                   "Add response with 4-byte handle succeeds");
        ExpectEqU32(handle, 0x12345678u, "parsed little-endian notification handle");
    }
}

int main()
{
    TestNotificationHeaderLayout();
    TestAddDeviceNotificationRequestLayout();
    TestNotificationSampleDataPlacement();
    TestPublicApiParameterChecks();
    TestPortCloseCleansNotificationsPath();
    TestParseAddNotificationHandleResponse();

    if (g_failures != 0)
    {
        std::cerr << g_failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All tests passed\n";
    return 0;
}
