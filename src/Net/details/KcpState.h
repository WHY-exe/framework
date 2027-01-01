#pragma once

#include "../KcpListener.h"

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
using KcpExecutor = boost::asio::strand<boost::asio::io_context::executor_type>;

struct KcpSendOperation {
	KcpSocket::SendHandler handler;
	std::size_t			   bytes			  = 0;
	std::size_t			   segments_remaining = 0;
	std::size_t			   pending_datagrams  = 0;
	bool				   completed		  = false;
};

struct KcpReceiveOperation {
	boost::asio::mutable_buffer buffer;
	KcpSocket::ReceiveHandler	handler;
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
	void SendHandshakeMessage(std::uint8_t type);
	void HandleHandshakeMessage(const std::vector<std::uint8_t>& message);
	void Establish();
	void StartClientReceive();
	void Update();
	void DrainMessages();
	void Input(const char* data, std::size_t size);
	void HandleKcpOutput(const char* data, std::size_t size);
	void CompleteOutput(const std::vector<std::shared_ptr<KcpSendOperation>>& operations,
		const boost::system::error_code&									  error);
	void CompleteSend(const std::shared_ptr<KcpSendOperation>& operation,
		const boost::system::error_code&					   error);
	void Close(const boost::system::error_code& reason = {});

	KcpExecutor														executor;
	boost::asio::steady_timer										timer;
	boost::asio::steady_timer										handshakeTimer;
	std::unique_ptr<Udp::socket>									socket;
	Udp::endpoint													remote;
	std::uint32_t													conversation;
	KcpOptions														options;
	bool															transportConnecting = false;
	bool															transportReady		= false;
	bool															clientSide			= false;
	bool															handshakeStarted	= false;
	bool															handshakeNonceKnown = false;
	bool															established			= false;
	std::uint64_t													handshakeNonce		= 0;
	ConnectHandler													connectHandler;
	boost::system::error_code										closeReason;
	std::function<void(const char*, std::size_t, OutputCompletion)> output;
	std::function<void()>											onClosed;
	std::function<void(const std::shared_ptr<KcpSocketState>&)>		onEstablished;
	std::array<char, 65536>											receiveBuffer{};
	std::deque<KcpReceiveOperation>									receiveOperations;
	std::deque<std::shared_ptr<KcpSendOperation>>					sendOperations;
	std::map<std::uint32_t, std::weak_ptr<KcpSendOperation>>		sentSegments;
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
void ConfigureKcp(const std::shared_ptr<KcpSocketState>& state);
} // namespace net::detail
