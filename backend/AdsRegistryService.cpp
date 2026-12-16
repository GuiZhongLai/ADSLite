#include "backend/AdsRegistryService.h"

#include "../standalone/wrap_endian.h"
#include "standalone/Log.h"

#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace adslite
{
    namespace registry
    {
        namespace
        {
            // 从枚举响应中拆出：valueName\0 + type(LE uint32) + data。
            // 成功时 outName 不含结尾 NUL；outType / outData 指向 data 缓冲内的字段。
            bool ParseEnumValueResponse(const uint8_t *data,
                                        uint32_t bytesRead,
                                        std::string *outName,
                                        uint32_t *outType,
                                        const uint8_t **outData,
                                        uint32_t *outDataLen)
            {
                if (!data || !outName || !outType || !outData || !outDataLen)
                {
                    return false;
                }

                if (bytesRead == 0)
                {
                    return false;
                }

                const size_t nameLen = 1 + strnlen(reinterpret_cast<const char *>(data), bytesRead);
                if (nameLen > bytesRead)
                {
                    return false;
                }

                if (bytesRead < nameLen + sizeof(uint32_t))
                {
                    return false;
                }

                outName->assign(reinterpret_cast<const char *>(data), nameLen - 1);
                *outType = bhf::ads::letoh<uint32_t>(data + nameLen);
                *outData = data + nameLen + sizeof(uint32_t);
                *outDataLen = bytesRead - static_cast<uint32_t>(nameLen + sizeof(uint32_t));
                return true;
            }
        }

        RegistryServiceClient::RegistryServiceClient(IAdsBackend &backend)
            : backend_(backend)
        {
        }

        AmsAddr RegistryServiceClient::BuildSystemServiceAddr(const AmsAddr *pAddr)
        {
            AmsAddr serviceAddr = *pAddr;
            // 与文件服务、启动进程一致：注册表访问固定走系统服务口 10000。
            serviceAddr.port = kSystemServicePort;
            return serviceAddr;
        }

        bool RegistryServiceClient::IsNullOrEmpty(const char *text)
        {
            return text == nullptr || text[0] == '\0';
        }

        int64_t RegistryServiceClient::WriteValue(uint16_t port,
                                                  const AmsAddr *pAddr,
                                                  const char *subKey,
                                                  const char *valueName,
                                                  uint32_t type,
                                                  const void *pData,
                                                  uint32_t length)
        {
            if (!pAddr || IsNullOrEmpty(subKey) || IsNullOrEmpty(valueName))
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            if (length > 0 && !pData)
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            const size_t subKeyLen = std::strlen(subKey);
            const size_t valueNameLen = std::strlen(valueName);
            const size_t maxU32 = static_cast<size_t>(std::numeric_limits<uint32_t>::max());

            // subKey\0 + valueName\0 + type(4) + data
            if (subKeyLen > maxU32 || valueNameLen > maxU32)
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            const size_t stringsAndNuls = subKeyLen + valueNameLen + 2;
            if (stringsAndNuls > maxU32 - sizeof(uint32_t))
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }
            if (static_cast<size_t>(length) > maxU32 - (stringsAndNuls + sizeof(uint32_t)))
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            const size_t totalPayload = stringsAndNuls + sizeof(uint32_t) + length;
            std::vector<uint8_t> payload;
            payload.reserve(totalPayload);

            payload.insert(payload.end(),
                           reinterpret_cast<const uint8_t *>(subKey),
                           reinterpret_cast<const uint8_t *>(subKey) + subKeyLen);
            payload.push_back(0);
            payload.insert(payload.end(),
                           reinterpret_cast<const uint8_t *>(valueName),
                           reinterpret_cast<const uint8_t *>(valueName) + valueNameLen);
            payload.push_back(0);

            const uint32_t leType = bhf::ads::htole(type);
            const uint8_t *typeBytes = reinterpret_cast<const uint8_t *>(&leType);
            payload.insert(payload.end(), typeBytes, typeBytes + sizeof(uint32_t));

            if (length > 0)
            {
                payload.insert(payload.end(),
                               reinterpret_cast<const uint8_t *>(pData),
                               reinterpret_cast<const uint8_t *>(pData) + length);
            }

            const AmsAddr serviceAddr = BuildSystemServiceAddr(pAddr);
            const int64_t ret = backend_.SyncWriteReq(port,
                                                      &serviceAddr,
                                                      kHkeyLocalMachine,
                                                      0,
                                                      static_cast<uint32_t>(payload.size()),
                                                      payload.data());
            if (ret != ADSERR_NOERR)
            {
                LOG_WARN("RegWriteValue failed ret=0x" << std::hex << ret
                                                       << ", subKey=" << subKey
                                                       << ", valueName=" << valueName);
            }
            return ret;
        }

        int64_t RegistryServiceClient::ReadValue(uint16_t port,
                                                 const AmsAddr *pAddr,
                                                 const char *subKey,
                                                 const char *valueName,
                                                 uint32_t *pType,
                                                 void *pData,
                                                 uint32_t length,
                                                 uint32_t *pBytesRead)
        {
            if (!pAddr || IsNullOrEmpty(subKey) || IsNullOrEmpty(valueName) || !pType)
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            if (length > 0 && !pData)
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            const size_t subKeyLen = std::strlen(subKey);
            if (subKeyLen == 0 || subKeyLen > static_cast<size_t>(std::numeric_limits<uint32_t>::max()) - 1)
            {
                return ADSERR_CLIENT_INVALIDPARM;
            }

            // 写出子键路径（含 NUL），按 AdsLib REGFLAG_ENUMVALUE_VTD 从 0xC0000000 起递增枚举。
            std::vector<uint8_t> writeKey(subKeyLen + 1);
            std::memcpy(writeKey.data(), subKey, subKeyLen);
            writeKey[subKeyLen] = 0;

            const AmsAddr serviceAddr = BuildSystemServiceAddr(pAddr);
            std::vector<uint8_t> readBuffer(kEnumReadBufferSize);

            for (uint32_t offset = kEnumValueFlag;
                 (offset & kEnumValueMask) == kEnumValueFlag;
                 ++offset)
            {
                uint32_t bytesRead = 0;
                const int64_t ret = backend_.SyncReadWriteReq(port,
                                                             &serviceAddr,
                                                             kHkeyLocalMachine,
                                                             offset,
                                                             static_cast<uint32_t>(readBuffer.size()),
                                                             readBuffer.data(),
                                                             static_cast<uint32_t>(writeKey.size()),
                                                             writeKey.data(),
                                                             &bytesRead);
                if (ret == ADSERR_DEVICE_NOTFOUND)
                {
                    // 枚举耗尽仍未匹配到目标值名。
                    return ADSERR_DEVICE_NOTFOUND;
                }
                if (ret != ADSERR_NOERR)
                {
                    LOG_WARN("RegReadValue enum failed ret=0x" << std::hex << ret
                                                              << ", subKey=" << subKey
                                                              << ", offset=0x" << offset);
                    return ret;
                }

                if (bytesRead > readBuffer.size())
                {
                    return ADSERR_DEVICE_INVALIDDATA;
                }

                std::string entryName;
                uint32_t entryType = 0;
                const uint8_t *entryData = nullptr;
                uint32_t entryDataLen = 0;
                if (!ParseEnumValueResponse(readBuffer.data(),
                                            bytesRead,
                                            &entryName,
                                            &entryType,
                                            &entryData,
                                            &entryDataLen))
                {
                    return ADSERR_DEVICE_INVALIDDATA;
                }

                if (entryName != valueName)
                {
                    continue;
                }

                *pType = entryType;
                if (pBytesRead)
                {
                    *pBytesRead = entryDataLen;
                }

                if (entryDataLen > length)
                {
                    return ADSERR_DEVICE_INVALIDSIZE;
                }

                if (entryDataLen > 0)
                {
                    std::memcpy(pData, entryData, entryDataLen);
                }
                return ADSERR_NOERR;
            }

            // offset 高位溢出（理论上不会走到）：视为未找到。
            return ADSERR_DEVICE_NOTFOUND;
        }
    }
}
