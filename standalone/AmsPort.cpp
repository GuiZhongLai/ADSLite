
#include "AmsPort.h"
#include "AmsAddr.h"

namespace std
{
	bool operator==(const AmsAddr &lhs, const AmsAddr &rhs)
	{
		return 0 == memcmp(&lhs, &rhs, sizeof(lhs));
	}
}

AmsPort::AmsPort()
	: tmms(DEFAULT_TIMEOUT), port(0)
{
}

void AmsPort::AddNotification(const AmsAddr ams, const uint32_t hNotify,
							  SharedDispatcher dispatcher)
{
	std::lock_guard<std::mutex> lock(mutex);
	dispatcherList.emplace(NotifyUUID{ams, hNotify}, dispatcher);
}

void AmsPort::Close()
{
	std::map<NotifyUUID, SharedDispatcher> pending;
	uint32_t timeoutMs = DEFAULT_TIMEOUT;
	{
		std::lock_guard<std::mutex> lock(mutex);
		pending.swap(dispatcherList);
		timeoutMs = tmms;
		tmms = DEFAULT_TIMEOUT;
		port = 0;
	}
	// 在锁外发送 Del，避免 Close/Del 与接收线程互相卡住。
	for (auto &d : pending)
	{
		d.second->Erase(d.first.second, timeoutMs);
	}
}

long AmsPort::DelNotification(const AmsAddr ams, uint32_t hNotify)
{
	SharedDispatcher dispatcher;
	uint32_t timeoutMs = DEFAULT_TIMEOUT;
	{
		std::lock_guard<std::mutex> lock(mutex);
		auto it = dispatcherList.find({ams, hNotify});
		if (it == dispatcherList.end())
		{
			return ADSERR_CLIENT_REMOVEHASH;
		}
		dispatcher = it->second;
		timeoutMs = tmms;
		dispatcherList.erase(it);
	}
	// 网络删除不持有 port mutex，避免与接收路径互相等待。
	return dispatcher->Erase(hNotify, timeoutMs);
}

bool AmsPort::IsOpen() const
{
	return !!port;
}

uint16_t AmsPort::Open(uint16_t __port)
{
	port = __port;
	return port;
}
