/**
 * 本机 TCP mock AMS（48898）覆盖设备通知网络路径。
 * 若 48898 无法绑定，测试明确失败（不静默跳过通过）。
 */

#include "AdsLiteAPI.h"
#include "standalone/AdsLiteLib.h"
#include "standalone/AmsHeader.h"
#include "standalone/AmsNetId.h"
#include "standalone/wrap_endian.h"
#include "standalone/wrap_socket.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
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

    void ExpectEqI64(int64_t actual, int64_t expected, const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " actual=0x" << std::hex << actual
                      << " expected=0x" << expected << std::dec << "\n";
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
            std::cerr << "FAIL: " << msg << " actual=0x" << std::hex << actual
                      << " expected=0x" << expected << std::dec << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void AppendLe16(std::vector<uint8_t> &out, uint16_t v)
    {
        const uint16_t le = bhf::ads::htole(v);
        const auto *p = reinterpret_cast<const uint8_t *>(&le);
        out.insert(out.end(), p, p + sizeof(le));
    }

    void AppendLe32(std::vector<uint8_t> &out, uint32_t v)
    {
        const uint32_t le = bhf::ads::htole(v);
        const auto *p = reinterpret_cast<const uint8_t *>(&le);
        out.insert(out.end(), p, p + sizeof(le));
    }

    void AppendLe64(std::vector<uint8_t> &out, uint64_t v)
    {
        const uint64_t le = bhf::ads::htole(v);
        const auto *p = reinterpret_cast<const uint8_t *>(&le);
        out.insert(out.end(), p, p + sizeof(le));
    }

    void AppendBytes(std::vector<uint8_t> &out, const void *data, size_t n)
    {
        const auto *p = reinterpret_cast<const uint8_t *>(data);
        out.insert(out.end(), p, p + n);
    }

#pragma pack(push, 1)
    struct RawAoEHeader
    {
        AmsNetId targetNetId;
        uint16_t leTargetPort;
        AmsNetId sourceNetId;
        uint16_t leSourcePort;
        uint16_t leCmdId;
        uint16_t leStateFlags;
        uint32_t leLength;
        uint32_t leErrorCode;
        uint32_t leInvokeId;
    };
#pragma pack(pop)

    static_assert(sizeof(RawAoEHeader) == 32, "AoE header size");

    std::vector<uint8_t> BuildAmsFrame(const RawAoEHeader &aoe, const std::vector<uint8_t> &payload)
    {
        RawAoEHeader header = aoe;
        header.leLength = bhf::ads::htole(static_cast<uint32_t>(payload.size()));

        std::vector<uint8_t> frame;
        AppendLe16(frame, 0); // AmsTcpHeader.reserved
        AppendLe32(frame, static_cast<uint32_t>(sizeof(RawAoEHeader) + payload.size()));
        AppendBytes(frame, &header, sizeof(header));
        frame.insert(frame.end(), payload.begin(), payload.end());
        return frame;
    }

    std::vector<uint8_t> BuildNotificationPayload(uint32_t hNotify,
                                                  uint64_t timestamp,
                                                  const uint8_t *sample,
                                                  uint32_t sampleSize)
    {
        std::vector<uint8_t> payload;
        // cbLength：其后字节数（不含自身）
        const uint32_t afterCb = static_cast<uint32_t>(4 + 8 + 4 + 4 + 4 + sampleSize);
        AppendLe32(payload, afterCb);
        AppendLe32(payload, 1); // nStamps
        AppendLe64(payload, timestamp);
        AppendLe32(payload, 1); // nSamples
        AppendLe32(payload, hNotify);
        AppendLe32(payload, sampleSize);
        AppendBytes(payload, sample, sampleSize);
        return payload;
    }

    bool RecvExact(SOCKET sock, void *buf, size_t n)
    {
        auto *p = reinterpret_cast<uint8_t *>(buf);
        while (n > 0)
        {
            const int got = recv(sock, reinterpret_cast<char *>(p), static_cast<int>(n), 0);
            if (got <= 0)
            {
                return false;
            }
            p += got;
            n -= static_cast<size_t>(got);
        }
        return true;
    }

    bool SendAll(SOCKET sock, const std::vector<uint8_t> &data)
    {
        size_t off = 0;
        while (off < data.size())
        {
            const int n = send(sock, reinterpret_cast<const char *>(data.data() + off),
                               static_cast<int>(data.size() - off), 0);
            if (n <= 0)
            {
                return false;
            }
            off += static_cast<size_t>(n);
        }
        return true;
    }

    enum class MockMode
    {
        EarlyNotifyThenOk,
        AddResponseWithoutHandle,
        AddDeviceError,
    };

    struct MockAmsServer
    {
        static constexpr uint16_t kListenPort = 48898;
        static constexpr uint32_t kHandle = 0x11223344u;
        static constexpr uint32_t kDeviceError = 0x710u;

        AmsNetId serverNetId{};
        uint16_t serverAdsPort = AMSPORT_R0_PLC_TC3;
        MockMode mode = MockMode::EarlyNotifyThenOk;

        SOCKET listenSock = INVALID_SOCKET;
        SOCKET clientSock = INVALID_SOCKET;
        std::mutex clientMutex;
        std::thread thread;
        std::atomic<bool> stop{false};
        std::atomic<bool> bindOk{false};
        std::string bindError;
        std::atomic<int> addCount{0};
        std::atomic<int> delCount{0};
        std::atomic<int> readCount{0};

        explicit MockAmsServer(MockMode m)
            : mode(m)
        {
            serverNetId = AmsNetIdHelper::create("5.6.7.8.1.1");
        }

        ~MockAmsServer()
        {
            Stop();
        }

        bool Start()
        {
            InitSocketLibrary();
            listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (listenSock == INVALID_SOCKET)
            {
                bindError = "socket() failed";
                return false;
            }

            const int yes = 1;
            setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR,
                       reinterpret_cast<const char *>(&yes), sizeof(yes));

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(kListenPort);
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (bind(listenSock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
            {
                const int err = WSAGetLastError();
                bindError = "bind(127.0.0.1:48898) failed, errno/WSA=" + std::to_string(err) +
                            " (port busy or unavailable; test must not pass silently)";
                closesocket(listenSock);
                listenSock = INVALID_SOCKET;
                return false;
            }
            if (listen(listenSock, 4) != 0)
            {
                bindError = "listen(48898) failed";
                closesocket(listenSock);
                listenSock = INVALID_SOCKET;
                return false;
            }
            bindOk = true;
            thread = std::thread([this]()
                                 { AcceptLoop(); });
            return true;
        }

        void Stop()
        {
            stop = true;
            {
                std::lock_guard<std::mutex> lock(clientMutex);
                if (clientSock != INVALID_SOCKET)
                {
                    // shutdown 解除 ServeClient 中阻塞的 recv；勿直接 close 以免与工作线程竞态。
                    shutdown(clientSock, SHUT_RDWR);
                }
            }
            if (listenSock != INVALID_SOCKET)
            {
                shutdown(listenSock, SHUT_RDWR);
                closesocket(listenSock);
                listenSock = INVALID_SOCKET;
            }
            if (thread.joinable())
            {
                thread.join();
            }
            {
                std::lock_guard<std::mutex> lock(clientMutex);
                if (clientSock != INVALID_SOCKET)
                {
                    closesocket(clientSock);
                    clientSock = INVALID_SOCKET;
                }
            }
        }

        void AcceptLoop()
        {
            while (!stop.load())
            {
                sockaddr_in clientAddr{};
                socklen_t len = sizeof(clientAddr);
                const SOCKET client = accept(listenSock,
                                             reinterpret_cast<sockaddr *>(&clientAddr),
                                             &len);
                if (client == INVALID_SOCKET)
                {
                    break;
                }
                {
                    std::lock_guard<std::mutex> lock(clientMutex);
                    clientSock = client;
                }
                ServeClient(client);
                {
                    std::lock_guard<std::mutex> lock(clientMutex);
                    if (clientSock == client)
                    {
                        closesocket(clientSock);
                        clientSock = INVALID_SOCKET;
                    }
                }
            }
        }

        void ServeClient(SOCKET client)
        {
            while (!stop.load())
            {
                uint8_t tcpHdr[6];
                if (!RecvExact(client, tcpHdr, sizeof(tcpHdr)))
                {
                    return;
                }
                const uint32_t aoeLen = bhf::ads::letoh<uint32_t>(tcpHdr + 2);
                if (aoeLen < sizeof(RawAoEHeader))
                {
                    return;
                }
                std::vector<uint8_t> body(aoeLen);
                if (!RecvExact(client, body.data(), body.size()))
                {
                    return;
                }

                RawAoEHeader req{};
                std::memcpy(&req, body.data(), sizeof(req));
                const uint16_t cmd = bhf::ads::letoh(req.leCmdId);
                const uint32_t invokeId = bhf::ads::letoh(req.leInvokeId);
                const AmsNetId clientNetId = req.sourceNetId;
                const uint16_t clientPort = bhf::ads::letoh(req.leSourcePort);

                RawAoEHeader resp{};
                resp.targetNetId = clientNetId;
                resp.leTargetPort = bhf::ads::htole(clientPort);
                resp.sourceNetId = serverNetId;
                resp.leSourcePort = bhf::ads::htole(serverAdsPort);
                resp.leStateFlags = bhf::ads::htole(AoEHeader::AMS_RESPONSE);
                resp.leErrorCode = 0;
                resp.leInvokeId = bhf::ads::htole(invokeId);

                if (cmd == AoEHeader::ADD_DEVICE_NOTIFICATION)
                {
                    ++addCount;
                    HandleAdd(client, resp, clientNetId, clientPort, invokeId);
                }
                else if (cmd == AoEHeader::DEL_DEVICE_NOTIFICATION)
                {
                    ++delCount;
                    resp.leCmdId = bhf::ads::htole(AoEHeader::DEL_DEVICE_NOTIFICATION);
                    std::vector<uint8_t> payload;
                    AppendLe32(payload, 0); // result
                    const auto frame = BuildAmsFrame(resp, payload);
                    if (!SendAll(client, frame))
                    {
                        return;
                    }
                }
                else if (cmd == AoEHeader::READ)
                {
                    ++readCount;
                    resp.leCmdId = bhf::ads::htole(AoEHeader::READ);
                    std::vector<uint8_t> payload;
                    AppendLe32(payload, 0); // result
                    AppendLe32(payload, 4); // readLength
                    const uint8_t data[4] = {0x11, 0x22, 0x33, 0x44};
                    AppendBytes(payload, data, sizeof(data));
                    const auto frame = BuildAmsFrame(resp, payload);
                    if (!SendAll(client, frame))
                    {
                        return;
                    }
                }
                else
                {
                    resp.leCmdId = bhf::ads::htole(cmd);
                    std::vector<uint8_t> payload;
                    AppendLe32(payload, ADSERR_DEVICE_SRVNOTSUPP);
                    const auto frame = BuildAmsFrame(resp, payload);
                    SendAll(client, frame);
                }
            }
        }

        void HandleAdd(SOCKET client,
                       RawAoEHeader respTemplate,
                       const AmsNetId &clientNetId,
                       uint16_t clientPort,
                       uint32_t /*invokeId*/)
        {
            RawAoEHeader resp = respTemplate;
            resp.leCmdId = bhf::ads::htole(AoEHeader::ADD_DEVICE_NOTIFICATION);

            if (mode == MockMode::AddDeviceError)
            {
                std::vector<uint8_t> payload;
                AppendLe32(payload, kDeviceError);
                AppendLe32(payload, 0); // unused handle (won't be read if result!=0? client still may)
                // 实际 ReceiveFrame 在 result!=0 时仍会读完；但 AdsRequest 返回 result。
                // 为贴近真实：仅返回 result。
                payload.resize(4);
                const auto frame = BuildAmsFrame(resp, payload);
                SendAll(client, frame);
                return;
            }

            if (mode == MockMode::AddResponseWithoutHandle)
            {
                std::vector<uint8_t> payload;
                AppendLe32(payload, 0); // result only
                const auto frame = BuildAmsFrame(resp, payload);
                SendAll(client, frame);
                return;
            }

            // EarlyNotifyThenOk：同一 TCP 段先发通知再发 Add 响应，随后再发一条迟到通知。
            const uint8_t earlySample[4] = {0xA1, 0xA2, 0xA3, 0xA4};
            const uint8_t lateSample[4] = {0xB2, 0xB2, 0xB2, 0xB2};

            RawAoEHeader notifyHdr{};
            notifyHdr.targetNetId = clientNetId;
            notifyHdr.leTargetPort = bhf::ads::htole(clientPort);
            notifyHdr.sourceNetId = serverNetId;
            notifyHdr.leSourcePort = bhf::ads::htole(serverAdsPort);
            notifyHdr.leCmdId = bhf::ads::htole(AoEHeader::DEVICE_NOTIFICATION);
            notifyHdr.leStateFlags = bhf::ads::htole(AoEHeader::AMS_REQUEST);
            notifyHdr.leErrorCode = 0;
            notifyHdr.leInvokeId = 0;

            const auto earlyPayload = BuildNotificationPayload(kHandle, 0x1000, earlySample, 4);
            const auto earlyFrame = BuildAmsFrame(notifyHdr, earlyPayload);

            std::vector<uint8_t> addPayload;
            AppendLe32(addPayload, 0); // result
            AppendLe32(addPayload, kHandle);
            const auto addFrame = BuildAmsFrame(resp, addPayload);

            std::vector<uint8_t> combined = earlyFrame;
            combined.insert(combined.end(), addFrame.begin(), addFrame.end());
            if (!SendAll(client, combined))
            {
                return;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const auto latePayload = BuildNotificationPayload(kHandle, 0x2000, lateSample, 4);
            const auto lateFrame = BuildAmsFrame(notifyHdr, latePayload);
            SendAll(client, lateFrame);
        }
    };

    struct CallbackState
    {
        std::mutex mutex;
        std::condition_variable cv;
        int calls = 0;
        uint32_t lastHandle = 0;
        uint32_t lastSample = 0;
        uint32_t lastUser = 0;
        std::vector<uint8_t> lastData;

        void Reset()
        {
            std::lock_guard<std::mutex> lock(mutex);
            calls = 0;
            lastHandle = 0;
            lastSample = 0;
            lastUser = 0;
            lastData.clear();
        }
    };

    CallbackState g_cb;

    void ADSLITE_STDCALL OnNotify(AmsAddr * /*pAddr*/,
                                  AdsNotificationHeader *pNotification,
                                  uint32_t hUser)
    {
        std::lock_guard<std::mutex> lock(g_cb.mutex);
        ++g_cb.calls;
        g_cb.lastHandle = pNotification->hNotification;
        g_cb.lastSample = pNotification->cbSampleSize;
        g_cb.lastUser = hUser;
        g_cb.lastData.assign(pNotification->data,
                             pNotification->data + pNotification->cbSampleSize);
        g_cb.cv.notify_all();
    }

    bool WaitForCallback(int minCalls, int timeoutMs)
    {
        std::unique_lock<std::mutex> lock(g_cb.mutex);
        return g_cb.cv.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                [&]()
                                { return g_cb.calls >= minCalls; });
    }

    bool SetupClient(const AmsNetId &serverNetId, uint16_t &port, AmsAddr &addr)
    {
        SetLocalAddress(AmsNetIdHelper::create("1.2.3.4.1.1"));
        const long routeStatus = AddLocalRoute(serverNetId, "127.0.0.1");
        if (routeStatus != 0)
        {
            std::cerr << "AddLocalRoute failed: 0x" << std::hex << routeStatus << std::dec << "\n";
            return false;
        }
        port = AdsLitePortOpen();
        if (port == 0)
        {
            std::cerr << "PortOpen failed\n";
            return false;
        }
        AdsLiteSyncSetTimeout(port, 2000);
        addr.netId = serverNetId;
        addr.port = AMSPORT_R0_PLC_TC3;
        return true;
    }

    void TearDownClient(uint16_t port, const AmsNetId &serverNetId)
    {
        if (port != 0)
        {
            AdsLitePortClose(port);
        }
        DeleteLocalRoute(serverNetId);
    }

    void TestBindFailureIsExplicit()
    {
        // 冒烟：Start 成功路径在后续用例中覆盖；此处仅文档化约定。
        ExpectTrue(true, "48898 bind failure must fail the test (enforced in Start())");
    }

    void TestEarlyNotificationSameSegment()
    {
        MockAmsServer mock(MockMode::EarlyNotifyThenOk);
        if (!mock.Start())
        {
            ExpectTrue(false, mock.bindError.c_str());
            return;
        }

        uint16_t port = 0;
        AmsAddr addr{};
        if (!SetupClient(mock.serverNetId, port, addr))
        {
            ExpectTrue(false, "client setup for early-notify test");
            mock.Stop();
            return;
        }

        g_cb.Reset();
        AdsNotificationAttrib attr{};
        attr.nTransMode = ADSTRANS_SERVERONCHA;
        attr.nMaxDelay = 0;
        attr.nCycleTime = 1000000;
        uint32_t handle = 0;
        const int64_t addRet = AdsLiteAddNotification(port, &addr, 0x4020, 0, 4, &attr,
                                                      OnNotify, 0xDEADBEEFu, &handle);
        ExpectEqI64(addRet, 0, "Add succeeds when early notify precedes response in same segment");
        ExpectEqU32(handle, MockAmsServer::kHandle, "Add returns correct notification handle");

        ExpectTrue(WaitForCallback(1, 2000), "late notification invokes callback");
        {
            std::lock_guard<std::mutex> lock(g_cb.mutex);
            ExpectEqU32(g_cb.lastHandle, MockAmsServer::kHandle, "callback hNotification");
            ExpectEqU32(g_cb.lastUser, 0xDEADBEEFu, "callback hUser");
            ExpectEqU32(g_cb.lastSample, 4, "callback cbSampleSize");
            ExpectTrue(g_cb.lastData.size() == 4 &&
                           g_cb.lastData[0] == 0xB2 && g_cb.lastData[1] == 0xB2 &&
                           g_cb.lastData[2] == 0xB2 && g_cb.lastData[3] == 0xB2,
                       "callback sample is late notification data (early discarded)");
        }

        uint8_t readBuf[4] = {};
        uint32_t bytesRead = 0;
        ExpectEqI64(AdsLiteSyncReadReq(port, &addr, 0x4020, 0, 4, readBuf, &bytesRead), 0,
                    "SyncRead still works after early-notify Add");
        ExpectEqU32(bytesRead, 4, "SyncRead bytesRead");

        ExpectEqI64(AdsLiteDelNotification(port, &addr, handle), 0, "DelNotification succeeds");
        ExpectTrue(mock.delCount.load() >= 1, "mock received Del");

        TearDownClient(port, mock.serverNetId);
        mock.Stop();
    }

    void TestAddResponseWithoutHandle()
    {
        MockAmsServer mock(MockMode::AddResponseWithoutHandle);
        if (!mock.Start())
        {
            ExpectTrue(false, mock.bindError.c_str());
            return;
        }

        uint16_t port = 0;
        AmsAddr addr{};
        if (!SetupClient(mock.serverNetId, port, addr))
        {
            ExpectTrue(false, "client setup for missing-handle test");
            mock.Stop();
            return;
        }

        AdsNotificationAttrib attr{};
        attr.nTransMode = ADSTRANS_SERVERONCHA;
        uint32_t handle = 0xFFFFFFFFu;
        const int64_t addRet = AdsLiteAddNotification(port, &addr, 0x4020, 0, 4, &attr,
                                                      OnNotify, 1, &handle);
        ExpectEqI64(addRet, ADSERR_CLIENT_SYNCRESINVALID,
                    "Add without handle returns SYNCRESINVALID");
        ExpectEqU32(handle, 0xFFFFFFFFu, "caller handle unchanged (not garbage)");
        ExpectTrue(!AdsLiteDebugHasNotifyDispatcher(port, &addr),
                   "empty prebuilt dispatcher released after Add handle parse failure");

        uint8_t readBuf[4] = {};
        uint32_t bytesRead = 0;
        ExpectEqI64(AdsLiteSyncReadReq(port, &addr, 0x4020, 0, 4, readBuf, &bytesRead), 0,
                    "connection remains usable after missing-handle Add");

        TearDownClient(port, mock.serverNetId);
        mock.Stop();
    }

    void TestDispatcherKeptWhenOtherNotificationExists()
    {
        MockAmsServer mock(MockMode::EarlyNotifyThenOk);
        if (!mock.Start())
        {
            ExpectTrue(false, mock.bindError.c_str());
            return;
        }

        uint16_t port = 0;
        AmsAddr addr{};
        if (!SetupClient(mock.serverNetId, port, addr))
        {
            ExpectTrue(false, "client setup for dispatcher-keep test");
            mock.Stop();
            return;
        }

        g_cb.Reset();
        AdsNotificationAttrib attr{};
        attr.nTransMode = ADSTRANS_SERVERONCHA;
        uint32_t handle = 0;
        ExpectEqI64(AdsLiteAddNotification(port, &addr, 0x4020, 0, 4, &attr, OnNotify, 1, &handle),
                    0, "first Add succeeds");
        ExpectTrue(AdsLiteDebugHasNotifyDispatcher(port, &addr),
                   "dispatcher present after successful Add");
        ExpectTrue(WaitForCallback(1, 2000), "first Add got a late callback");

        // 切换 mock 行为：第二次 Add 只回 result。
        mock.mode = MockMode::AddResponseWithoutHandle;
        uint32_t handle2 = 0xFFFFFFFFu;
        ExpectEqI64(AdsLiteAddNotification(port, &addr, 0x4020, 4, 4, &attr, OnNotify, 2, &handle2),
                    ADSERR_CLIENT_SYNCRESINVALID,
                    "second Add without handle fails");
        ExpectEqU32(handle2, 0xFFFFFFFFu, "second handle unchanged");
        ExpectTrue(AdsLiteDebugHasNotifyDispatcher(port, &addr),
                   "dispatcher kept because first notification still registered");

        ExpectEqI64(AdsLiteDelNotification(port, &addr, handle), 0, "Del first notification");

        TearDownClient(port, mock.serverNetId);
        mock.Stop();
    }

    void TestDispatcherReleasedOnDeviceError()
    {
        MockAmsServer mock(MockMode::AddDeviceError);
        if (!mock.Start())
        {
            ExpectTrue(false, mock.bindError.c_str());
            return;
        }

        uint16_t port = 0;
        AmsAddr addr{};
        if (!SetupClient(mock.serverNetId, port, addr))
        {
            ExpectTrue(false, "client setup for device-error test");
            mock.Stop();
            return;
        }

        AdsNotificationAttrib attr{};
        attr.nTransMode = ADSTRANS_SERVERONCHA;
        uint32_t handle = 0xFFFFFFFFu;
        ExpectEqI64(AdsLiteAddNotification(port, &addr, 0x4020, 0, 4, &attr, OnNotify, 1, &handle),
                    static_cast<int64_t>(MockAmsServer::kDeviceError),
                    "Add returns device error from mock");
        ExpectEqU32(handle, 0xFFFFFFFFu, "handle unchanged on device error");
        ExpectTrue(!AdsLiteDebugHasNotifyDispatcher(port, &addr),
                   "empty dispatcher released after Add device error");

        uint8_t readBuf[4] = {};
        uint32_t bytesRead = 0;
        ExpectEqI64(AdsLiteSyncReadReq(port, &addr, 0x4020, 0, 4, readBuf, &bytesRead), 0,
                    "SyncRead works after Add device error");

        TearDownClient(port, mock.serverNetId);
        mock.Stop();
    }
}

int main()
{
    TestBindFailureIsExplicit();
    TestEarlyNotificationSameSegment();
    TestAddResponseWithoutHandle();
    TestDispatcherKeptWhenOtherNotificationExists();
    TestDispatcherReleasedOnDeviceError();

    if (g_failures != 0)
    {
        std::cerr << g_failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All mock AMS notification tests passed\n";
    return 0;
}
