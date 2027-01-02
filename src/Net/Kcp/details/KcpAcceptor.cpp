#include "../../details/InvokeHandler.h"
#include "KcpFec.h"
#include "KcpState.h"

#include <fec.h>
#include <ikcp.h>

#include <boost/asio/bind_executor.hpp>

#include <utility>
#include <vector>

namespace net::detail {
KcpListenerState::KcpListenerState(KcpExecutor executor_, const Udp::endpoint& bindTo,
	KcpOptions options_)
	: executor(std::move(executor_))
	, socket(executor)
	, options(std::move(options_)) {
	socket.open(bindTo.protocol());
	socket.bind(bindTo);
	local = socket.local_endpoint();
}

void KcpListenerState::StartReceive() {
	if (!open.load()) {
		return;
	}
	auto self = shared_from_this();
	socket.async_receive_from(boost::asio::buffer(receiveBuffer), receiveFrom,
		boost::asio::bind_executor(executor, [self](const boost::system::error_code& error, std::size_t size) {
			self->HandleReceive(error, size);
		}));
}

void KcpListenerState::HandleReceive(const boost::system::error_code& error, std::size_t size) {
	if (!open.load()) {
		return;
	}
	if (error) {
		if (error != boost::asio::error::operation_aborted) {
			Close(error);
		}
		return;
	}
	HandleDatagram(receiveFrom, receiveBuffer.data(), size);
	StartReceive();
}

void KcpListenerState::HandleDatagram(const Udp::endpoint& remote, const char* data, std::size_t size) {
	if (!open.load() || size < 24) {
		return;
	}
	const bool fec_packet = KcpFec::IsFecPacket(data, size);
	auto	   peer_entry = peers.find(remote);
	if (peer_entry != peers.end()) {
		auto peer = peer_entry->second;
		if (peer && (fec_packet || (size >= 24 && peer->conversation == ikcp_getconv(data)))) {
			peer->Input(data, size);
		}
		return;
	}
	const char* kcp_data = data;
	if (fec_packet) {
		// A data shard keeps the KCP header after the FEC header. Parity shards
		// cannot identify a new peer and are accepted only after its data shard.
		if (size < 8 + 24 || static_cast<std::uint8_t>(data[4]) != FEC_TYPE_DATA) {
			return;
		}
		kcp_data += 8;
	}
	const auto conversation = ikcp_getconv(kcp_data);
	if (peers.size() >= options.maxSessions) {
		return;
	}

	auto peer	 = std::make_shared<KcpSocketState>(executor, conversation, options, false);
	peer->remote = remote;
	if (!ConfigureKcp(peer)) {
		peer->Close();
		return;
	}
	peer->transportReady						  = true;
	std::weak_ptr<KcpListenerState> weak_listener = shared_from_this();
	peer->output								  = [weak_listener, remote](const char* output_data, std::size_t output_size,
						KcpSocketState::OutputCompletion completion) {
		 auto listener = weak_listener.lock();
		 if (!listener || !listener->open.load()) {
			 completion(boost::asio::error::operation_aborted);
			 return;
		 }
		 auto bytes = std::make_shared<std::vector<char>>(output_data, output_data + output_size);
		 listener->socket.async_send_to(boost::asio::buffer(*bytes), remote,
											 boost::asio::bind_executor(listener->executor,
												 [bytes, completion = std::move(completion)](
					 const boost::system::error_code& send_error, std::size_t) {
					 completion(send_error);
				 }));
	};
	peer->onClosed = [weak_listener, remote] {
		if (auto listener = weak_listener.lock()) {
			listener->peers.erase(remote);
		}
	};
	peer->onEstablished = [weak_listener](const std::shared_ptr<KcpSocketState>& established_peer) {
		if (auto listener = weak_listener.lock(); listener && listener->open.load()) {
			listener->AcceptPeer(established_peer);
		} else {
			established_peer->Close(boost::asio::error::operation_aborted);
		}
	};
	peers.emplace(remote, peer);
	if (!peer->Input(data, size)) {
		peer->Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
		return;
	}
	peer->StartUpdate();
	peer->StartHandshakeTimeout();
	if (peer->open.load()) {
		peer->Update();
	}
}

void KcpListenerState::AcceptPeer(const std::shared_ptr<KcpSocketState>& peer) {
	KcpExecutionScope scope(this);
	KcpSocket		  socket(peer);
	if (!acceptHandlers.empty()) {
		auto handler = std::move(acceptHandlers.front());
		acceptHandlers.pop_front();
		KcpExecutionScope peer_scope(peer.get());
		InvokeHandler(handler, boost::system::error_code{}, std::move(socket));
	} else {
		accepted.push_back(std::move(socket));
	}
}

void KcpListenerState::Close(const boost::system::error_code& reason) {
	if (!open.exchange(false)) {
		return;
	}
	closeReason = reason ? reason : boost::asio::error::operation_aborted;
	boost::system::error_code ignored;
	socket.cancel(ignored);
	socket.close(ignored);
	auto pending_accepts = std::move(acceptHandlers);
	acceptHandlers.clear();
	for (auto& handler : pending_accepts) {
		InvokeHandler(handler, closeReason, KcpSocket{});
	}
	auto queued_peers = std::move(accepted);
	accepted.clear();
	for (auto& peer : queued_peers) {
		peer.close();
	}
	auto active_peers = std::move(peers);
	peers.clear();
	for (auto& entry : active_peers) {
		entry.second->Close(closeReason);
	}
}
} // namespace net::detail
