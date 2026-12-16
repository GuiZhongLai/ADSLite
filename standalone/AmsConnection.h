
#pragma once

#include "AmsPort.h"
#include "Sockets.h"
#include "Router.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <thread>

using Timepoint = std::chrono::steady_clock::time_point;
#define WAITING_FOR_RESPONSE ((uint32_t)0xFFFFFFFF)

struct AmsRequest
{
	Frame frame;
	const AmsAddr &destAddr;
	uint16_t port;
	uint16_t cmdId;
	bool allowReconnectRetry;
	uint32_t bufferLength;
	void *buffer;
	uint32_t *bytesRead;
	Timepoint deadline;

	AmsRequest(const AmsAddr &ams, uint16_t __port, uint16_t __cmdId,
			   bool __allowReconnectRetry = false,
			   uint32_t __bufferLength = 0, void *__buffer = nullptr,
			   uint32_t *__bytesRead = nullptr, size_t payloadLength = 0)
		: frame(sizeof(AmsTcpHeader) + sizeof(AoEHeader) +
				payloadLength),
		  destAddr(ams), port(__port), cmdId(__cmdId), allowReconnectRetry(__allowReconnectRetry), bufferLength(__bufferLength), buffer(__buffer), bytesRead(__bytesRead)
	{
	}

	void SetDeadline(uint32_t tmms)
	{
		deadline = std::chrono::steady_clock::now();
		deadline += std::chrono::milliseconds(tmms);
	}
};

struct AmsResponse
{
	std::atomic<AmsRequest *> request;
	std::atomic<uint32_t> invokeId;

	AmsResponse();
	void Notify(uint32_t error);
	void Release();

	// wait for response or timeout and return received errorCode or ADSERR_CLIENT_SYNCTIMEOUT
	uint32_t Wait();

private:
	std::mutex mutex;
	std::condition_variable cv;
	uint32_t errorCode;
};

struct AmsConnection
{
	AmsConnection(Router &__router,
				  const struct addrinfo *destination = nullptr);
	~AmsConnection();

	SharedDispatcher
	CreateNotifyMapping(uint32_t hNotify,
						std::shared_ptr<Notification> notification);
	/** 在发送 ADD_DEVICE_NOTIFICATION 之前为 (port, amsAddr) 建立 dispatcher，避免通知早到导致丢弃失败并退出接收线程。 */
	SharedDispatcher EnsureNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr);
	/**
	 * Add 失败且该 (port, amsAddr) 下尚无已登记通知时，移除预建的空 dispatcher。
	 * 若仍有其它通知占用同一 dispatcher，则不移除。
	 */
	void ReleaseEmptyNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr);
#if defined(ADSLITE_TEST_BUILD)
	bool HasNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr) const;
#endif
	long DeleteNotification(const AmsAddr &amsAddr, uint32_t hNotify,
							uint32_t tmms, uint16_t port);
	long AdsRequest(AmsRequest &request, uint32_t timeout);

	/**
	 * Confirm if this AmsConnection is connected to one of the target addresses.
	 * @param[in] targetAddresses pointer to a previously allocated list of
	 *           "struct addrinfo" returned by getaddrinfo(3).
	 * @return true, this connection can be used to reach one of the targetAddresses.
	 */
	bool IsConnectedTo(const struct addrinfo *targetAddresses) const;

private:
	friend struct AmsRouter;
	Router &router;
	TcpSocket socket;
	std::thread receiver;
	std::atomic<bool> stopping;
	std::atomic<size_t> refCount;
	std::atomic<uint32_t> invokeId;
	std::array<AmsResponse, Router::NUM_PORTS_MAX> queue;

	template <class T>
	void ReceiveFrame(AmsResponse *response, size_t length,
					  uint32_t aoeError) const;
	bool ReceiveNotification(const AoEHeader &header);
	bool ReceiveJunk(size_t bytesToRead) const;
	/** Multi-chunk read. nullptr timeout blocks; non-null timeval is a total
	 * remaining-time budget across chunks (converted to an absolute deadline). */
	bool Receive(void *buffer, size_t bytesToRead,
				 timeval *timeout = nullptr) const;
	/** Multi-chunk read that recomputes remaining time from @p deadline each chunk. */
	bool Receive(void *buffer, size_t bytesToRead,
				 const Timepoint &deadline) const;
	/** Block-until-data reads with short select wakeups so cable loss / shutdown can progress. */
	bool ReceiveWithIdlePoll(void *buffer, size_t bytesToRead) const;
	template <class T>
	bool Receive(T &buffer) const
	{
		return Receive(&buffer, sizeof(T));
	}
	bool HandleReadError(SocketError error) const;
	AmsResponse *Write(AmsRequest &request, const AmsAddr srcAddr);
	void Recv();
	void TryRecv();
	uint32_t GetInvokeId();
	AmsResponse *Reserve(AmsRequest *request, uint16_t port);
	AmsResponse *GetPending(uint32_t id, uint16_t port);

	std::map<VirtualConnection, SharedDispatcher> dispatcherList;
	mutable std::recursive_mutex dispatcherListMutex;
	SharedDispatcher DispatcherListAdd(const VirtualConnection &connection);
	SharedDispatcher DispatcherListGet(const VirtualConnection &connection);

public:
	const uint32_t ownIp;
};
