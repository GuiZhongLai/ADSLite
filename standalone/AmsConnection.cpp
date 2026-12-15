
#include "AmsConnection.h"
#include "Log.h"
#include "AmsAddr.h"

/** Max time recv thread may stay inside select() while idle (cable unplug / shutdown). */
static constexpr int kRecvIdlePollMs = 500;

AmsResponse::AmsResponse()
	: request(nullptr), errorCode(WAITING_FOR_RESPONSE)
{
}

void AmsResponse::Notify(const uint32_t error)
{
	std::unique_lock<std::mutex> lock(mutex);
	errorCode = error;
	cv.notify_all();
}

uint32_t AmsResponse::Wait()
{
	std::unique_lock<std::mutex> lock(mutex);

	cv.wait_until(lock, request.load()->deadline,
				  [&]()
				  { return !invokeId.load(); });

	if (invokeId.exchange(0))
	{
		/* invokeId wasn't consumed -> AmsConnection::recv() didn't got a valid response until now */
		return ADSERR_CLIENT_SYNCTIMEOUT;
	}

	/* AmsConnection::recv() is currently processing a response and using the user supplied buffer, we need to wait until that finished */
	cv.wait(lock, [&]()
			{ return errorCode != WAITING_FOR_RESPONSE; });
	return errorCode;
}

SharedDispatcher
AmsConnection::DispatcherListAdd(const VirtualConnection &connection)
{
	const auto dispatcher = DispatcherListGet(connection);
	if (dispatcher)
	{
		return dispatcher;
	}
	std::lock_guard<std::recursive_mutex> lock(dispatcherListMutex);
	return dispatcherList
		.emplace(connection,
				 std::make_shared<NotificationDispatcher>(std::bind(
					 &AmsConnection::DeleteNotification, this,
					 connection.second, std::placeholders::_1,
					 std::placeholders::_2, connection.first)))
		.first->second;
}

SharedDispatcher
AmsConnection::DispatcherListGet(const VirtualConnection &connection)
{
	std::lock_guard<std::recursive_mutex> lock(dispatcherListMutex);

	const auto it = dispatcherList.find(connection);
	if (it != dispatcherList.end())
	{
		return it->second;
	}
	return {};
}

AmsConnection::AmsConnection(Router &__router,
							 const struct addrinfo *const destination)
	: router(__router), socket(destination), stopping(false), refCount(0), invokeId(0), ownIp(socket.Connect())
{
	receiver = std::thread(&AmsConnection::TryRecv, this);
}

AmsConnection::~AmsConnection()
{
	stopping.store(true);
	socket.Shutdown();
	socket.Close();
	if (receiver.joinable())
	{
		receiver.join();
	}
}

SharedDispatcher
AmsConnection::CreateNotifyMapping(uint32_t hNotify,
								   std::shared_ptr<Notification> notification)
{
	auto dispatcher = DispatcherListAdd(notification->connection);
	notification->hNotify(hNotify);
	dispatcher->Emplace(hNotify, notification);
	return dispatcher;
}

SharedDispatcher
AmsConnection::EnsureNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr)
{
	return DispatcherListAdd(VirtualConnection{port, amsAddr});
}

void AmsConnection::ReleaseEmptyNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr)
{
	const VirtualConnection connection{port, amsAddr};
	SharedDispatcher doomed;
	{
		std::lock_guard<std::recursive_mutex> lock(dispatcherListMutex);
		const auto it = dispatcherList.find(connection);
		if (it == dispatcherList.end())
		{
			return;
		}
		if (!it->second->IsEmpty())
		{
			return;
		}
		doomed = std::move(it->second);
		dispatcherList.erase(it);
	}
	// 在锁外析构，避免 join 通知线程时持有 dispatcherListMutex。
}

#if defined(ADSLITE_TEST_BUILD)
bool AmsConnection::HasNotifyDispatcher(uint16_t port, const AmsAddr &amsAddr) const
{
	std::lock_guard<std::recursive_mutex> lock(dispatcherListMutex);
	return dispatcherList.find(VirtualConnection{port, amsAddr}) != dispatcherList.end();
}
#endif

long AmsConnection::DeleteNotification(const AmsAddr &amsAddr, uint32_t hNotify,
									   uint32_t tmms, uint16_t port)
{
	AmsRequest request{amsAddr,
					   port,
					   AoEHeader::DEL_DEVICE_NOTIFICATION,
					   false,
					   0,
					   nullptr,
					   nullptr,
					   sizeof(hNotify)};
	request.frame.prepend(bhf::ads::htole(hNotify));
	return AdsRequest(request, tmms);
}

bool AmsConnection::IsConnectedTo(const struct addrinfo *targetAddresses) const
{
	return socket.IsConnectedTo(targetAddresses);
}

AmsResponse *AmsConnection::Write(AmsRequest &request, const AmsAddr srcAddr)
{
	const AoEHeader aoeHeader{request.destAddr.netId,
							  request.destAddr.port,
							  srcAddr.netId,
							  srcAddr.port,
							  request.cmdId,
							  static_cast<uint32_t>(request.frame.size()),
							  GetInvokeId()};
	request.frame.prepend<AoEHeader>(aoeHeader);

	const AmsTcpHeader header{static_cast<uint32_t>(
		request.frame.size())};
	request.frame.prepend<AmsTcpHeader>(header);

	auto response = Reserve(&request, srcAddr.port);

	if (!response)
	{
		return nullptr;
	}

	response->invokeId.store(aoeHeader.invokeId());
	if (request.frame.size() != socket.write(request.frame))
	{
		response->Release();
		return nullptr;
	}
	return response;
}

long AmsConnection::AdsRequest(AmsRequest &request, const uint32_t timeout)
{
	AmsAddr srcAddr;
	const auto status = router.GetLocalAddress(request.port, &srcAddr);
	if (status)
	{
		return status;
	}
	request.SetDeadline(timeout);
	AmsResponse *response = Write(request, srcAddr);
	if (response)
	{
		const auto errorCode = response->Wait();

		response->Release();
		return errorCode;
	}
	return -1;
}

uint32_t AmsConnection::GetInvokeId()
{
	uint32_t result;
	do
	{
		result = invokeId.fetch_add(1);
	} while (!result);
	return result;
}

AmsResponse *AmsConnection::GetPending(const uint32_t id, const uint16_t port)
{
	const uint16_t portIndex = port - Router::PORT_BASE;
	if (portIndex >= Router::NUM_PORTS_MAX)
	{
		LOG_WARN("Port 0x" << std::hex << port << " is out of range");
		return nullptr;
	}

	auto currentId = id;
	if (queue[portIndex].invokeId.compare_exchange_strong(currentId, 0))
	{
		return &queue[portIndex];
	}
	LOG_WARN("InvokeId mismatch: waiting for 0x" << std::hex << currentId
												 << " received 0x" << id);
	return nullptr;
}

AmsResponse *AmsConnection::Reserve(AmsRequest *request, const uint16_t port)
{
	AmsRequest *isFree = nullptr;
	if (!queue[port - Router::PORT_BASE].request.compare_exchange_strong(
			isFree, request))
	{
		LOG_WARN("Port: " << port << " already in use as " << isFree);
		return nullptr;
	}
	return &queue[port - Router::PORT_BASE];
}

void AmsResponse::Release()
{
	errorCode = WAITING_FOR_RESPONSE;
	request.store(nullptr);
}

bool AmsConnection::HandleReadError(SocketError error) const
{
	if (error == SocketError::None)
	{
		return true;
	}

	if (error == SocketError::Timeout)
	{
		throw Socket::TimeoutEx("select() timeout");
	}

	if (stopping.load() &&
		(error == SocketError::ConnectionClosed ||
		 error == SocketError::NotSocket ||
		 error == SocketError::IoError))
	{
		return false;
	}

	if (error == SocketError::ConnectionClosed)
	{
		throw std::runtime_error("connection closed by remote");
	}

	throw std::runtime_error("socket read failed");
}

bool AmsConnection::Receive(void *buffer, size_t bytesToRead,
							timeval *timeout) const
{
	/* Blocking (timeout == nullptr): loop until all bytes arrive. */
	if (!timeout)
	{
		auto pos = reinterpret_cast<uint8_t *>(buffer);
		while (bytesToRead)
		{
			SocketError error = SocketError::None;
			const size_t bytesRead = socket.read(pos, bytesToRead, nullptr, error);
			if (!HandleReadError(error))
			{
				return false;
			}
			bytesToRead -= bytesRead;
			pos += bytesRead;
		}
		return true;
	}

	/* Timed: treat the initial timeval as a TOTAL budget across multi-chunk
	 * reads. Socket::Select copies timeval (so Linux remaining-time is not
	 * written back); convert once to an absolute deadline and recompute. */
	const auto deadline = std::chrono::steady_clock::now() +
						  std::chrono::seconds(timeout->tv_sec) +
						  std::chrono::microseconds(timeout->tv_usec);
	return Receive(buffer, bytesToRead, deadline);
}

bool AmsConnection::ReceiveWithIdlePoll(void *buffer, size_t bytesToRead) const
{
	auto pos = reinterpret_cast<uint8_t *>(buffer);
	while (bytesToRead)
	{
		/* Re-init every call: Linux select() mutates timeval; a zeroed leftover
		 * would spin with immediate timeouts after the first idle poll. */
		timeval idleTv{0, kRecvIdlePollMs * 1000};
		SocketError error = SocketError::None;
		const size_t bytesRead =
			socket.read(pos, bytesToRead, &idleTv, error);
		if (error == SocketError::Timeout)
		{
			if (stopping.load())
			{
				return false;
			}
			continue;
		}
		if (!HandleReadError(error))
		{
			return false;
		}
		bytesToRead -= bytesRead;
		pos += bytesRead;
	}
	return true;
}

bool AmsConnection::Receive(void *buffer, size_t bytesToRead,
							const Timepoint &deadline) const
{
	auto pos = reinterpret_cast<uint8_t *>(buffer);
	while (bytesToRead)
	{
		/* Recompute remaining time each read so a copied/non-mutating select
		 * still respects the absolute deadline across multi-chunk receives. */
		const auto now = std::chrono::steady_clock::now();
		const auto usec = std::chrono::duration_cast<std::chrono::microseconds>(
							  deadline - now)
							  .count();
		if (usec <= 0)
		{
			throw Socket::TimeoutEx("deadline reached already!!!");
		}

		timeval timeout{(long)(usec / 1000000), (int)(usec % 1000000)};
		SocketError error = SocketError::None;
		const size_t bytesRead = socket.read(pos, bytesToRead, &timeout, error);
		if (!HandleReadError(error))
		{
			return false;
		}
		bytesToRead -= bytesRead;
		pos += bytesRead;
	}
	return true;
}

bool AmsConnection::ReceiveJunk(size_t bytesToRead) const
{
	uint8_t buffer[1024];
	while (bytesToRead > sizeof(buffer))
	{
		if (!ReceiveWithIdlePoll(buffer, sizeof(buffer)))
		{
			return false;
		}
		bytesToRead -= sizeof(buffer);
	}
	return ReceiveWithIdlePoll(buffer, bytesToRead);
}

template <class T>
void AmsConnection::ReceiveFrame(AmsResponse *const response, size_t bytesLeft,
								 uint32_t aoeError) const
{
	AmsRequest *const request = response->request.load();
	const auto responseId = response->invokeId.load();
	T header;

	if (aoeError)
	{
		response->Notify(aoeError);
		ReceiveJunk(bytesLeft);
		return;
	}

	if (bytesLeft > sizeof(header) + request->bufferLength)
	{
		LOG_WARN("Frame too long: "
				 << std::dec << bytesLeft << '>'
				 << sizeof(header) + request->bufferLength);
		response->Notify(ADSERR_DEVICE_INVALIDSIZE);
		ReceiveJunk(bytesLeft);
		return;
	}

	try
	{
		if (!Receive(&header, sizeof(header), request->deadline))
		{
			// GetPending 已消费 invokeId：必须 Notify，否则 AdsRequest::Wait 会永久阻塞。
			response->Notify(ADSERR_CLIENT_ERROR);
			return;
		}
		bytesLeft -= sizeof(header);
		if (!Receive(request->buffer, bytesLeft, request->deadline))
		{
			response->Notify(ADSERR_CLIENT_ERROR);
			return;
		}

		if (request->bytesRead)
		{
			// We already checked bytesLeft <= request->bufferLength
			const auto v = static_cast<std::remove_pointer<decltype(AmsRequest::bytesRead)>::type>(bytesLeft);
			*(request->bytesRead) = v;
		}
		response->Notify(header.result());
	}
	catch (const Socket::TimeoutEx &)
	{
		LOG_WARN("InvokeId of response: " << std::dec << responseId
										  << " timed out");
		response->Notify(ADSERR_CLIENT_SYNCTIMEOUT);
		ReceiveJunk(bytesLeft);
	}
}

bool AmsConnection::ReceiveNotification(const AoEHeader &header)
{
	const auto dispatcher = DispatcherListGet(
		VirtualConnection{header.targetPort(), header.sourceAms()});
	if (!dispatcher)
	{
		LOG_WARN("No dispatcher found for notification");
		// 丢弃该帧并继续接收：通知可能早于 Add 响应到达；切勿因此结束接收线程。
		return ReceiveJunk(header.length());
	}

	auto &ring = dispatcher->ring;
	auto bytesLeft = header.length();
	if (bytesLeft + sizeof(bytesLeft) > ring.BytesFree())
	{
		ReceiveJunk(bytesLeft);
		LOG_WARN("port " << std::dec << header.targetPort()
						 << " receive buffer was full");
		return false;
	}

	/** store AoEHeader.length() in ring buffer to support notification parsing */
	for (size_t i = 0; i < sizeof(bytesLeft); ++i)
	{
		*ring.write = (bytesLeft >> (8 * i)) & 0xFF;
		ring.Write(1);
	}

	auto chunk = ring.WriteChunk();
	while (bytesLeft > chunk)
	{
		if (!ReceiveWithIdlePoll(ring.write, chunk))
		{
			return false;
		}
		ring.Write(chunk);
		// We already checked bytesLeft > chunk, well it was not obvious enough for MSVC
		bytesLeft -= static_cast<decltype(bytesLeft)>(chunk);
		chunk = ring.WriteChunk();
	}
	if (!ReceiveWithIdlePoll(ring.write, bytesLeft))
	{
		return false;
	}
	ring.Write(bytesLeft);
	dispatcher->Notify();
	return true;
}

void AmsConnection::TryRecv()
{
	try
	{
		Recv();
	}
	catch (const std::runtime_error &e)
	{
		if (!stopping.load())
		{
			LOG_INFO(e.what());
		}
	}
	catch (const std::exception &e)
	{
		if (!stopping.load())
		{
			LOG_INFO(e.what());
		}
	}
}

void AmsConnection::Recv()
{
	AmsTcpHeader amsTcpHeader;
	AoEHeader aoeHeader;
	for (; ownIp && !stopping.load();)
	{
		if (!ReceiveWithIdlePoll(&amsTcpHeader, sizeof(amsTcpHeader)))
		{
			return;
		}
		if (amsTcpHeader.length() < sizeof(aoeHeader))
		{
			LOG_WARN("Frame to short to be AoE");
			if (!ReceiveJunk(amsTcpHeader.length()))
			{
				return;
			}
			continue;
		}

		if (!ReceiveWithIdlePoll(&aoeHeader, sizeof(aoeHeader)))
		{
			return;
		}
		if (aoeHeader.cmdId() == AoEHeader::DEVICE_NOTIFICATION)
		{
			if (!ReceiveNotification(aoeHeader))
			{
				return;
			}
			continue;
		}

		auto response = GetPending(aoeHeader.invokeId(),
								   aoeHeader.targetPort());
		if (!response)
		{
			LOG_WARN("No response pending");
			if (!ReceiveJunk(aoeHeader.length()))
			{
				return;
			}
			continue;
		}

		switch (aoeHeader.cmdId())
		{
		case AoEHeader::READ_DEVICE_INFO:
		case AoEHeader::WRITE:
		case AoEHeader::READ_STATE:
		case AoEHeader::WRITE_CONTROL:
		case AoEHeader::ADD_DEVICE_NOTIFICATION:
		case AoEHeader::DEL_DEVICE_NOTIFICATION:
			ReceiveFrame<AoEResponseHeader>(response,
											aoeHeader.length(),
											aoeHeader.errorCode());
			continue;

		case AoEHeader::READ:
		case AoEHeader::READ_WRITE:
			ReceiveFrame<AoEReadResponseHeader>(
				response, aoeHeader.length(),
				aoeHeader.errorCode());
			continue;

		default:
			LOG_WARN("Unkown AMS command id");
			response->Notify(ADSERR_CLIENT_SYNCRESINVALID);
			if (!ReceiveJunk(aoeHeader.length()))
			{
				return;
			}
		}
	}
}
