#pragma once

#include "AmsNetId.h"
#include "AmsConnection.h"

#include <map>
#include <memory>
#include <vector>

class AmsRouter : Router
{
public:
	AmsRouter(AmsNetId netId = AmsNetId{});

	uint16_t OpenPort();
	long ClosePort(uint16_t port);
	long GetLocalAddress(uint16_t port, AmsAddr *pAddr);
	void SetLocalAddress(AmsNetId netId);
	long GetTimeout(uint16_t port, uint32_t &timeout);
	long SetTimeout(uint16_t port, uint32_t timeout);
	long AddNotification(AmsRequest &request, uint32_t *pNotification,
						 std::shared_ptr<Notification> notify);
	long DelNotification(uint16_t port, const AmsAddr *pAddr,
						 uint32_t hNotification);

	long AddRoute(AmsNetId ams, const std::string &host);
	void DelRoute(const AmsNetId &ams);
	/** Copy of the route's connection. The shared_ptr keeps it alive after the router lock is released. */
	std::shared_ptr<AmsConnection> GetConnection(const AmsNetId &amsDest);
	long AdsRequest(AmsRequest &request);

private:
	AmsNetId localAddr;
	std::recursive_mutex mutex;
	std::condition_variable_any connection_attempt_events;
	std::map<AmsNetId, std::tuple<>> connection_attempts;
	std::vector<std::shared_ptr<AmsConnection>> connections;
	std::map<AmsNetId, std::shared_ptr<AmsConnection>> mapping;
	std::map<AmsNetId, std::string> routeHosts;

	std::array<AmsPort, NUM_PORTS_MAX> ports;

	void AwaitConnectionAttempts(const AmsNetId &ams, std::unique_lock<std::recursive_mutex> &lock);
	/** If no route still references @a conn, removes it from @a connections.
	 *  Drop the returned shared_ptr after releasing the mutex. In-flight
	 *  AdsRequest holders keep the object alive until they finish. */
	std::shared_ptr<AmsConnection> DeleteIfLastConnection(const AmsConnection *conn);
	void InvalidateRouteConnection(const AmsNetId &ams, const AmsConnection *expectedConnection = nullptr);
	bool IsRecoverableTransportFailure(long status) const;
};