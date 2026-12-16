#pragma once

#include "../AdsLiteDef.h"
#include "IAdsBackend.h"

#include <cstdint>

namespace adslite
{
    namespace registry
    {
        // 目标设备 HKLM 注册表按名读写（系统服务口 10000）。
        // 协议对齐 Beckhoff AdsLib RegistryAccess：写走 SyncWrite，读靠枚举匹配值名。
        class RegistryServiceClient
        {
        public:
            explicit RegistryServiceClient(IAdsBackend &backend);

            // 枚举 subKey 下的值，按 valueName 匹配后返回类型与数据。
            // length 不足时写入 pType / pBytesRead，返回 ADSERR_DEVICE_INVALIDSIZE。
            int64_t ReadValue(uint16_t port,
                              const AmsAddr *pAddr,
                              const char *subKey,
                              const char *valueName,
                              uint32_t *pType,
                              void *pData,
                              uint32_t length,
                              uint32_t *pBytesRead);

            // 将单个值写入 HKLM：载荷为 subKey\0 + valueName\0 + type(LE) + data。
            int64_t WriteValue(uint16_t port,
                               const AmsAddr *pAddr,
                               const char *subKey,
                               const char *valueName,
                               uint32_t type,
                               const void *pData,
                               uint32_t length);

        private:
            static constexpr uint16_t kSystemServicePort = 10000;
            static constexpr uint32_t kHkeyLocalMachine = 200;
            static constexpr uint32_t kEnumValueFlag = 0xC0000000u;
            static constexpr uint32_t kEnumValueMask = 0xC0000000u;
            static constexpr uint32_t kEnumReadBufferSize = 0x800u;

            static AmsAddr BuildSystemServiceAddr(const AmsAddr *pAddr);
            static bool IsNullOrEmpty(const char *text);

            IAdsBackend &backend_;
        };
    }
}
