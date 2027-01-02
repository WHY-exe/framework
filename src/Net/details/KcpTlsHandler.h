#pragma once

#include "KcpReceiveQueue.h"
#include "KcpTlsSession.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace net::detail {

// Bridges TLS's byte stream to KcpSocketState's message-oriented KCP transport.
class KcpTlsHandler {
public:
	using Packet		  = KcpTlsSession::Packet;
	using HandshakeResult = KcpTlsSession::HandshakeResult;
	using PacketSender	  = std::function<bool(const std::vector<Packet>&, std::size_t*)>;
	using ReadyHandler	  = std::function<void()>;

	bool Initialize(bool clientSide, const std::string& identity, const std::string& psk,
		std::size_t maxMessageSize, PacketSender packetSender, ReadyHandler readyHandler);
	bool StartHandshake();
	bool ReceiveMessage(const std::uint8_t* data, std::size_t size);
	bool WriteMessage(const std::uint8_t* data, std::size_t size,
		std::size_t& segmentCount);
	bool HasPendingMessages() const noexcept { return !messages_.empty(); }
	void DeliverMessages(KcpReceiveQueue& receiveQueue);

private:
	bool DecodeMessages(const std::vector<std::uint8_t>& plaintext);
	void NotifyReady();

	KcpTlsSession						  session_;
	std::size_t							  maxMessageSize_ = 0;
	std::vector<std::uint8_t>			  plaintextBuffer_;
	std::deque<std::vector<std::uint8_t>> messages_;
	PacketSender						  packetSender_;
	ReadyHandler						  readyHandler_;
	bool								  readyNotified_ = false;
};

} // namespace net::detail
