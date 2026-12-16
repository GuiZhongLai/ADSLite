#include "AdsLiteAPI.h"
#include "AdsLiteDef.h"
#include "backend/AdsRegistryService.h"
#include "backend/IAdsBackend.h"
#include "standalone/wrap_endian.h"

#include <cstdint>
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
            std::cerr << "FAIL: " << msg << " actual=0x" << std::hex << actual
                      << " expected=0x" << expected << std::dec << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    void ExpectBytes(const std::vector<uint8_t> &actual,
                     const std::vector<uint8_t> &expected,
                     const char *msg)
    {
        if (actual != expected)
        {
            std::cerr << "FAIL: " << msg << " size actual=" << actual.size()
                      << " expected=" << expected.size() << "\n";
            ++g_failures;
        }
        else
        {
            std::cout << "PASS: " << msg << "\n";
        }
    }

    AmsAddr MakeAddr()
    {
        AmsAddr addr{};
        addr.netId.b[0] = 192;
        addr.netId.b[1] = 168;
        addr.netId.b[2] = 1;
        addr.netId.b[3] = 10;
        addr.netId.b[4] = 1;
        addr.netId.b[5] = 1;
        addr.port = 851; // 调用方 PLC 口，服务应覆盖为 10000
        return addr;
    }

    std::vector<uint8_t> BuildEnumResponse(const char *name, uint32_t type, const void *data, uint32_t dataLen)
    {
        std::vector<uint8_t> out;
        const size_t nameLen = std::strlen(name);
        out.insert(out.end(), reinterpret_cast<const uint8_t *>(name),
                   reinterpret_cast<const uint8_t *>(name) + nameLen);
        out.push_back(0);
        const uint32_t leType = bhf::ads::htole(type);
        const uint8_t *typeBytes = reinterpret_cast<const uint8_t *>(&leType);
        out.insert(out.end(), typeBytes, typeBytes + sizeof(uint32_t));
        if (dataLen > 0 && data)
        {
            out.insert(out.end(),
                       reinterpret_cast<const uint8_t *>(data),
                       reinterpret_cast<const uint8_t *>(data) + dataLen);
        }
        return out;
    }

    // 仅用于本测试文件：记录 SyncWrite / SyncReadWrite 调用并回放枚举响应。
    class MockAmsBackend : public IAdsBackend
    {
    public:
        struct WriteCall
        {
            uint16_t port = 0;
            AmsAddr addr{};
            uint32_t indexGroup = 0;
            uint32_t indexOffset = 0;
            std::vector<uint8_t> payload;
        };

        struct ReadWriteCall
        {
            uint16_t port = 0;
            AmsAddr addr{};
            uint32_t indexGroup = 0;
            uint32_t indexOffset = 0;
            uint32_t readLength = 0;
            std::vector<uint8_t> writePayload;
        };

        std::vector<WriteCall> writes;
        std::vector<ReadWriteCall> readWrites;
        std::vector<std::vector<uint8_t>> enumResponses; // 按枚举次序回放；耗尽后返回 NOTFOUND
        int64_t writeStatus = ADSERR_NOERR;
        int64_t readWriteStatus = ADSERR_NOERR; // 非 NOTFOUND 的强制错误（优先于回放）

        int64_t GetDeviceNetId(const char *, AmsNetId *) override { return ADSERR_DEVICE_SRVNOTSUPP; }
        int64_t DiscoverDevices(const char *,
                                const AdsLiteDiscoveryOptions *,
                                AdsLiteDiscoveryDeviceInfo *,
                                uint32_t,
                                uint32_t *,
                                uint32_t *) override { return ADSERR_DEVICE_SRVNOTSUPP; }
        int64_t InitRouting(const char *, AmsNetId *) override { return ADSERR_DEVICE_SRVNOTSUPP; }
        int64_t InitRoutingEx(const char *, AmsNetId *, const char *, const char *) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }
        void ShutdownRouting(AmsNetId *) override {}
        void SetLocalAddress(const char *) override {}
        int64_t GetLocalAddress(uint16_t, AmsAddr *) override { return ADSERR_DEVICE_SRVNOTSUPP; }
        uint16_t PortOpen() override { return 1; }
        int64_t PortClose(uint16_t) override { return ADSERR_NOERR; }
        int64_t SyncSetTimeout(uint16_t, uint32_t) override { return ADSERR_NOERR; }
        int64_t SyncGetTimeout(uint16_t, uint32_t *) override { return ADSERR_NOERR; }
        int64_t SyncReadReq(uint16_t, const AmsAddr *, uint32_t, uint32_t, uint32_t, void *, uint32_t *) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }
        int64_t SyncReadStateReq(uint16_t, const AmsAddr *, uint16_t *, uint16_t *) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }
        int64_t SyncWriteControlReq(uint16_t, const AmsAddr *, uint16_t, uint16_t, uint32_t, const void *) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }
        int64_t AddNotification(uint16_t,
                                const AmsAddr *,
                                uint32_t,
                                uint32_t,
                                uint32_t,
                                const AdsNotificationAttrib *,
                                PAdsNotificationFuncEx,
                                uint32_t,
                                uint32_t *) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }
        int64_t DelNotification(uint16_t, const AmsAddr *, uint32_t) override
        {
            return ADSERR_DEVICE_SRVNOTSUPP;
        }

        int64_t SyncWriteReq(uint16_t port,
                             const AmsAddr *pAddr,
                             uint32_t indexGroup,
                             uint32_t indexOffset,
                             uint32_t length,
                             const void *pBuffer) override
        {
            WriteCall call;
            call.port = port;
            if (pAddr)
            {
                call.addr = *pAddr;
            }
            call.indexGroup = indexGroup;
            call.indexOffset = indexOffset;
            if (length > 0 && pBuffer)
            {
                const uint8_t *bytes = static_cast<const uint8_t *>(pBuffer);
                call.payload.assign(bytes, bytes + length);
            }
            writes.push_back(call);
            return writeStatus;
        }

        int64_t SyncReadWriteReq(uint16_t port,
                                 const AmsAddr *pAddr,
                                 uint32_t indexGroup,
                                 uint32_t indexOffset,
                                 uint32_t readLength,
                                 void *pReadData,
                                 uint32_t writeLength,
                                 const void *pWriteData,
                                 uint32_t *pBytesRead) override
        {
            ReadWriteCall call;
            call.port = port;
            if (pAddr)
            {
                call.addr = *pAddr;
            }
            call.indexGroup = indexGroup;
            call.indexOffset = indexOffset;
            call.readLength = readLength;
            if (writeLength > 0 && pWriteData)
            {
                const uint8_t *bytes = static_cast<const uint8_t *>(pWriteData);
                call.writePayload.assign(bytes, bytes + writeLength);
            }
            readWrites.push_back(call);

            if (readWriteStatus != ADSERR_NOERR)
            {
                return readWriteStatus;
            }

            const size_t index = readWrites.size() - 1;
            if (index >= enumResponses.size())
            {
                return ADSERR_DEVICE_NOTFOUND;
            }

            const std::vector<uint8_t> &response = enumResponses[index];
            if (response.size() > readLength)
            {
                return ADSERR_DEVICE_INVALIDSIZE;
            }
            if (pReadData && !response.empty())
            {
                std::memcpy(pReadData, response.data(), response.size());
            }
            if (pBytesRead)
            {
                *pBytesRead = static_cast<uint32_t>(response.size());
            }
            return ADSERR_NOERR;
        }
    };

    void TestWritePayloadAndTarget()
    {
        MockAmsBackend mock;
        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();

        const char *subKey = "SOFTWARE\\ADSLite\\Test";
        const char *valueName = "StationName";
        const char szData[] = "pn-device-01";
        const uint32_t dataLen = static_cast<uint32_t>(sizeof(szData)); // 含结尾 \0

        const int64_t ret = client.WriteValue(7,
                                              &addr,
                                              subKey,
                                              valueName,
                                              ADSLITE_REG_SZ,
                                              szData,
                                              dataLen);
        ExpectEqI64(ret, ADSERR_NOERR, "WriteValue success");
        ExpectTrue(mock.writes.size() == 1, "WriteValue issues one SyncWrite");
        if (mock.writes.empty())
        {
            return;
        }

        const MockAmsBackend::WriteCall &call = mock.writes[0];
        ExpectEqU32(call.addr.port, 10000, "WriteValue target AMS port is 10000");
        ExpectEqU32(call.indexGroup, 200, "WriteValue indexGroup is HKLM 200");
        ExpectEqU32(call.indexOffset, 0, "WriteValue indexOffset is 0");

        std::vector<uint8_t> expected;
        expected.insert(expected.end(),
                        reinterpret_cast<const uint8_t *>(subKey),
                        reinterpret_cast<const uint8_t *>(subKey) + std::strlen(subKey));
        expected.push_back(0);
        expected.insert(expected.end(),
                        reinterpret_cast<const uint8_t *>(valueName),
                        reinterpret_cast<const uint8_t *>(valueName) + std::strlen(valueName));
        expected.push_back(0);
        const uint32_t leType = bhf::ads::htole(static_cast<uint32_t>(ADSLITE_REG_SZ));
        expected.insert(expected.end(),
                        reinterpret_cast<const uint8_t *>(&leType),
                        reinterpret_cast<const uint8_t *>(&leType) + sizeof(uint32_t));
        expected.insert(expected.end(),
                        reinterpret_cast<const uint8_t *>(szData),
                        reinterpret_cast<const uint8_t *>(szData) + dataLen);
        ExpectBytes(call.payload, expected, "WriteValue payload matches AdsLib layout");
    }

    void TestWriteInvalidParams()
    {
        MockAmsBackend mock;
        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        const char data[] = "x";

        ExpectEqI64(client.WriteValue(1, nullptr, "k", "v", ADSLITE_REG_SZ, data, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects null addr");
        ExpectEqI64(client.WriteValue(1, &addr, nullptr, "v", ADSLITE_REG_SZ, data, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects null subKey");
        ExpectEqI64(client.WriteValue(1, &addr, "", "v", ADSLITE_REG_SZ, data, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects empty subKey");
        ExpectEqI64(client.WriteValue(1, &addr, "k", nullptr, ADSLITE_REG_SZ, data, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects null valueName");
        ExpectEqI64(client.WriteValue(1, &addr, "k", "", ADSLITE_REG_SZ, data, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects empty valueName");
        ExpectEqI64(client.WriteValue(1, &addr, "k", "v", ADSLITE_REG_SZ, nullptr, 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "WriteValue rejects null data with non-zero length");
        ExpectTrue(mock.writes.empty(), "invalid WriteValue does not touch AMS");
    }

    void TestReadMatchAndParse()
    {
        MockAmsBackend mock;
        const char otherData[] = "other";
        const char wantData[] = "pn-device-01";
        mock.enumResponses.push_back(
            BuildEnumResponse("OtherName", ADSLITE_REG_SZ, otherData, sizeof(otherData)));
        mock.enumResponses.push_back(
            BuildEnumResponse("StationName", ADSLITE_REG_SZ, wantData, sizeof(wantData)));

        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        uint32_t type = 0;
        char buffer[64] = {};
        uint32_t bytesRead = 0;

        const int64_t ret = client.ReadValue(3,
                                             &addr,
                                             "SOFTWARE\\ADSLite\\Test",
                                             "StationName",
                                             &type,
                                             buffer,
                                             sizeof(buffer),
                                             &bytesRead);
        ExpectEqI64(ret, ADSERR_NOERR, "ReadValue finds matching name");
        ExpectEqU32(type, ADSLITE_REG_SZ, "ReadValue returns REG_SZ type");
        ExpectEqU32(bytesRead, static_cast<uint32_t>(sizeof(wantData)), "ReadValue bytesRead includes NUL");
        ExpectTrue(std::strcmp(buffer, wantData) == 0, "ReadValue copies string data");
        ExpectTrue(mock.readWrites.size() == 2, "ReadValue enumerates until match");
        if (mock.readWrites.size() >= 2)
        {
            ExpectEqU32(mock.readWrites[0].addr.port, 10000, "ReadValue target AMS port is 10000");
            ExpectEqU32(mock.readWrites[0].indexGroup, 200, "ReadValue indexGroup is HKLM 200");
            ExpectEqU32(mock.readWrites[0].indexOffset, 0xC0000000u, "ReadValue enum starts at 0xC0000000");
            ExpectEqU32(mock.readWrites[1].indexOffset, 0xC0000001u, "ReadValue enum increments offset");

            const char *subKey = "SOFTWARE\\ADSLite\\Test";
            std::vector<uint8_t> expectedKey(reinterpret_cast<const uint8_t *>(subKey),
                                             reinterpret_cast<const uint8_t *>(subKey) + std::strlen(subKey) + 1);
            ExpectBytes(mock.readWrites[0].writePayload, expectedKey, "ReadValue writes subKey with NUL");
        }
    }

    void TestReadNotFound()
    {
        MockAmsBackend mock;
        const char data[] = "x";
        mock.enumResponses.push_back(BuildEnumResponse("A", ADSLITE_REG_SZ, data, sizeof(data)));
        mock.enumResponses.push_back(BuildEnumResponse("B", ADSLITE_REG_SZ, data, sizeof(data)));
        // 第三次及以后：mock 返回 NOTFOUND

        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        uint32_t type = 0;
        char buffer[16] = {};
        uint32_t bytesRead = 0;

        const int64_t ret = client.ReadValue(1,
                                             &addr,
                                             "SOFTWARE\\ADSLite\\Test",
                                             "Missing",
                                             &type,
                                             buffer,
                                             sizeof(buffer),
                                             &bytesRead);
        ExpectEqI64(ret, ADSERR_DEVICE_NOTFOUND, "ReadValue returns NOTFOUND when name missing");
        ExpectTrue(mock.readWrites.size() == 3, "ReadValue exhausts enum then stops");
    }

    void TestReadBufferTooSmall()
    {
        MockAmsBackend mock;
        const char wantData[] = "pn-device-01";
        mock.enumResponses.push_back(
            BuildEnumResponse("StationName", ADSLITE_REG_SZ, wantData, sizeof(wantData)));

        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        uint32_t type = 0;
        char tiny[4] = {};
        uint32_t bytesRead = 0;

        const int64_t ret = client.ReadValue(1,
                                             &addr,
                                             "SOFTWARE\\ADSLite\\Test",
                                             "StationName",
                                             &type,
                                             tiny,
                                             sizeof(tiny),
                                             &bytesRead);
        ExpectEqI64(ret, ADSERR_DEVICE_INVALIDSIZE, "ReadValue reports INVALIDSIZE when buffer too small");
        ExpectEqU32(type, ADSLITE_REG_SZ, "ReadValue still reports type on INVALIDSIZE");
        ExpectEqU32(bytesRead, static_cast<uint32_t>(sizeof(wantData)), "ReadValue reports required size");
    }

    void TestReadInvalidParamsAndMalformed()
    {
        MockAmsBackend mock;
        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        uint32_t type = 0;
        char buffer[8] = {};
        uint32_t bytesRead = 0;

        ExpectEqI64(client.ReadValue(1, nullptr, "k", "v", &type, buffer, sizeof(buffer), &bytesRead),
                    ADSERR_CLIENT_INVALIDPARM,
                    "ReadValue rejects null addr");
        ExpectEqI64(client.ReadValue(1, &addr, "", "v", &type, buffer, sizeof(buffer), &bytesRead),
                    ADSERR_CLIENT_INVALIDPARM,
                    "ReadValue rejects empty subKey");
        ExpectEqI64(client.ReadValue(1, &addr, "k", "", &type, buffer, sizeof(buffer), &bytesRead),
                    ADSERR_CLIENT_INVALIDPARM,
                    "ReadValue rejects empty valueName");
        ExpectEqI64(client.ReadValue(1, &addr, "k", "v", nullptr, buffer, sizeof(buffer), &bytesRead),
                    ADSERR_CLIENT_INVALIDPARM,
                    "ReadValue rejects null pType");
        ExpectEqI64(client.ReadValue(1, &addr, "k", "v", &type, nullptr, 4, &bytesRead),
                    ADSERR_CLIENT_INVALIDPARM,
                    "ReadValue rejects null pData with non-zero length");
        ExpectTrue(mock.readWrites.empty(), "invalid ReadValue does not touch AMS");

        // 响应缺少类型字段
        mock.enumResponses.push_back(std::vector<uint8_t>{'A', 0});
        const int64_t bad = client.ReadValue(1, &addr, "k", "A", &type, buffer, sizeof(buffer), &bytesRead);
        ExpectEqI64(bad, ADSERR_DEVICE_INVALIDDATA, "ReadValue rejects truncated enum response");
    }

    void TestReadSizeQueryWithZeroLength()
    {
        MockAmsBackend mock;
        const char wantData[] = "abc";
        mock.enumResponses.push_back(
            BuildEnumResponse("StationName", ADSLITE_REG_SZ, wantData, sizeof(wantData)));

        adslite::registry::RegistryServiceClient client(mock);
        AmsAddr addr = MakeAddr();
        uint32_t type = 0;
        uint32_t bytesRead = 0;
        const int64_t ret = client.ReadValue(1,
                                             &addr,
                                             "SOFTWARE\\ADSLite\\Test",
                                             "StationName",
                                             &type,
                                             nullptr,
                                             0,
                                             &bytesRead);
        ExpectEqI64(ret, ADSERR_DEVICE_INVALIDSIZE, "zero-length buffer returns INVALIDSIZE for size query");
        ExpectEqU32(bytesRead, static_cast<uint32_t>(sizeof(wantData)), "size query reports required bytes");
        ExpectEqU32(type, ADSLITE_REG_SZ, "size query reports type");
    }

    void TestPublicApiSymbolsLink()
    {
        // 确认导出符号可链接；不触达真实设备（参数校验即返回）。
        ExpectEqI64(AdsLiteRegWriteValue(1, nullptr, "k", "v", ADSLITE_REG_SZ, "x", 2),
                    ADSERR_CLIENT_INVALIDPARM,
                    "AdsLiteRegWriteValue rejects null addr");
        uint32_t type = 0;
        ExpectEqI64(AdsLiteRegReadValue(1, nullptr, "k", "v", &type, nullptr, 0, nullptr),
                    ADSERR_CLIENT_INVALIDPARM,
                    "AdsLiteRegReadValue rejects null addr");
    }
}

int main()
{
    TestWritePayloadAndTarget();
    TestWriteInvalidParams();
    TestReadMatchAndParse();
    TestReadNotFound();
    TestReadBufferTooSmall();
    TestReadInvalidParamsAndMalformed();
    TestReadSizeQueryWithZeroLength();
    TestPublicApiSymbolsLink();

    if (g_failures != 0)
    {
        std::cerr << g_failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All tests passed\n";
    return 0;
}
