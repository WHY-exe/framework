#pragma once

#include "../KcpListener.h"
#include "KcpFec.h"
#include "KcpHandshake.h"
#include "KcpReceiveQueue.h"
#include "KcpSendQueue.h"
#include "KcpTlsHandler.h"

#include <ikcp.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>
#include <boost/system/error_code.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace net::detail {
using KcpExecutor = boost::asio::strand<boost::asio::executor>;

class KcpExecutionScope {
public:
	explicit KcpExecutionScope(const void* state) noexcept
		: previous_(current) {
		current = state;
	}
	~KcpExecutionScope() {
		current = previous_;
	}

	KcpExecutionScope(const KcpExecutionScope&)			   = delete;
	KcpExecutionScope& operator=(const KcpExecutionScope&) = delete;
	KcpExecutionScope(KcpExecutionScope&&)				   = delete;
	KcpExecutionScope& operator=(KcpExecutionScope&&)	   = delete;

	static bool IsCurrent(const void* state) noexcept {
		return current == state;
	}

private:
	const void*							   previous_;
	inline static thread_local const void* current = nullptr;
};

struct KcpSocketState : std::enable_shared_from_this<KcpSocketState> {
	using Udp			   = boost::asio::ip::udp;
	using SendHandler	   = KcpSocket::SendHandler;
	using ReceiveHandler   = KcpSocket::ReceiveHandler;
	using ConnectHandler   = std::function<void(boost::system::error_code)>;
	using OutputCompletion = std::function<void(boost::system::error_code)>;

	KcpSocketState(KcpExecutor executor, std::uint32_t conversation, KcpOptions options, bool clientSide);
	KcpSocketState(const KcpSocketState&)			 = delete;
	KcpSocketState& operator=(const KcpSocketState&) = delete;
	KcpSocketState(KcpSocketState&&)				 = delete;
	KcpSocketState& operator=(KcpSocketState&&)		 = delete;
	~KcpSocketState();

	void StartUpdate();
	void BeginConnect(ConnectHandler handler);
	void StartHandshakeTimeout();
	void Establish();
	void FinishEstablish();
	bool QueueTlsPackets(const std::vector<KcpTlsHandler::Packet>& packets,
		std::size_t*											   segmentCount = nullptr);
	void StartClientReceive();
	void Update();
	void DrainMessages();
	bool Input(const char* data, std::size_t size);
	bool InputKcp(const char* data, std::size_t size);
	void HandleKcpOutput(const char* data, std::size_t size);
	void Close(const boost::system::error_code& reason = {});

	KcpExecutor														executor;
	boost::asio::steady_timer										timer;
	boost::asio::steady_timer										handshakeTimer;
	std::unique_ptr<Udp::socket>									socket;
	Udp::endpoint													remote;
	std::uint32_t													conversation;
	KcpOptions														options;
	KcpFec															fec;
	bool															transportConnecting	 = false;
	bool															transportReady		 = false;
	bool															clientSide			 = false;
	bool															kcpHandshakeComplete = false;
	bool															established			 = false;
	KcpHandshake													handshake;
	std::unique_ptr<KcpTlsHandler>									tls;
	ConnectHandler													connectHandler;
	boost::system::error_code										closeReason;
	std::function<void(const char*, std::size_t, OutputCompletion)> output;
	std::function<void()>											onClosed;
	std::function<void(const std::shared_ptr<KcpSocketState>&)>		onEstablished;
	std::array<char, 65536>											receiveBuffer{};
	KcpReceiveQueue													receiveQueue;
	KcpSendQueue													sendQueue;
	std::atomic_bool												open{ true };
	ikcpcb*															kcp = nullptr;
};

struct KcpListenerState : std::enable_shared_from_this<KcpListenerState> {
	using Udp			= boost::asio::ip::udp;
	using AcceptHandler = KcpListener::AcceptHandler;

	KcpListenerState(KcpExecutor executor, const Udp::endpoint& bindTo, KcpOptions options);
	void StartReceive();
	void HandleReceive(const boost::system::error_code& error, std::size_t size);
	void HandleDatagram(const Udp::endpoint& remote, const char* data, std::size_t size);
	void AcceptPeer(const std::shared_ptr<KcpSocketState>& peer);
	void Close(const boost::system::error_code& reason = {});

	KcpExecutor												 executor;
	Udp::socket												 socket;
	Udp::endpoint											 local;
	Udp::endpoint											 receiveFrom;
	std::array<char, 65536>									 receiveBuffer{};
	KcpOptions												 options;
	boost::system::error_code								 closeReason;
	std::map<Udp::endpoint, std::shared_ptr<KcpSocketState>> peers;
	std::deque<KcpSocket>									 accepted;
	std::deque<AcceptHandler>								 acceptHandlers;
	std::atomic_bool										 open{ true };
};

bool ValidKcpOptions(const KcpOptions& options);
bool ConfigureKcp(const std::shared_ptr<KcpSocketState>& state);
} // namespace net::detail
