#pragma once

#include "AdsECatService.h"
#include "AdsFileService.h"
#include "AdsRegistryService.h"
#include "AdsStartProcessService.h"
#include "IAdsBackend.h"
#include "TargetSystemInfo.h"

namespace adslite
{
    namespace backend
    {
        class BackendServices
        {
        public:
            explicit BackendServices(IAdsBackend &backend);

            IAdsBackend &Backend();
            targetinfo::TargetSystemInfo &TargetInfo();
            file::FileServiceClient &FileService();
            process::StartProcessClient &StartProcess();
            registry::RegistryServiceClient &RegistryService();
            ecat::ECatClient &ECat();

        private:
            IAdsBackend &backend_;
            targetinfo::TargetSystemInfo targetSystemInfo_;
            file::FileServiceClient fileServiceClient_;
            process::StartProcessClient startProcessClient_;
            registry::RegistryServiceClient registryServiceClient_;
            ecat::ECatClient ecatClient_;
        };

        BackendServices &GetBackendServices();
    }
}
