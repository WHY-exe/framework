#pragma once

#include "Misc/Error.h"

#include <boost/asio/async_result.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/executor.hpp>
#include <boost/asio/ip/udp.hpp>
#include <boost/system/error_code.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace net {
namespace detail {
struct KcpSocketState;
struct KcpListenerState;
} // namespace detail

struct KcpOptions {
	std::size_t maxSessions = 1024;
	// Maximum application message body in bytes; TLS framing overhead is separate.
	// KCP supports at most 255 default-MTU fragments per message.
	std::size_t maxMessageSize			 = 256 * 1024;
	int			updateIntervalMs		 = 20;
	int			sendWindow				 = 128;
	int			receiveWindow			 = 128;
	int			nodelay					 = 1;
	int			fastResend				 = 2;
	int			disableCongestionControl = 1;
	// Set both values to positive numbers to enable Reed-Solomon FEC packets.
	// Their sum must not exceed 256.
	// For interoperability with kcp-go/kcptun, 10 data shards and 3 parity
	// shards are the commonly used settings; configure them explicitly on both
	// endpoints when FEC is required.
	std::size_t fecDataShards	= 0;
	std::size_t fecParityShards = 0;
	// Maximum time allowed for the KCP handshake, on both client and listener peers.
	int handshakeTimeoutMs = 5000;
	// Optional TLS 1.3 external PSK. Configure the same identity and key on both
	// peers; leave both empty for plaintext KCP. tlsPsk is exactly 32 raw random
	// bytes, not a password; identity is 1-128 bytes.
	std::string tlsPskIdentity;
	std::string tlsPsk;
};

// Message-oriented reliable socket over UDP/KCP. Handlers are invoked on the
// socket's Asio strand. KcpSocket is movable, not copyable.
class KcpSocket {
public:
	using Udp			 = boost::asio::ip::udp;
	using Executor		 = boost::asio::executor;
	using SendHandler	 = std::function<void(boost::system::error_code, std::size_t)>;
	using ReceiveHandler = std::function<void(boost::system::error_code, std::size_t)>;
	using ConnHandler	 = std::function<void(boost::system::error_code)>;

	// Creates an unconnected KCP socket state. async_connect opens the UDP socket
	// and completes the mandatory KCP handshake before application I/O is allowed.
	static Result<KcpSocket> Make(boost::asio::io_context& context,
		std::uint32_t conversation, KcpOptions options = {});
	static Result<KcpSocket> Make(const Executor& executor,
		std::uint32_t conversation, KcpOptions options = {});

	KcpSocket() = default;
	~KcpSocket();
	KcpSocket(KcpSocket&& other) noexcept;
	KcpSocket& operator=(KcpSocket&& other) noexcept;
	KcpSocket(const KcpSocket&)			   = delete;
	KcpSocket& operator=(const KcpSocket&) = delete;
	// Opens/connects UDP and completes the mandatory KCP handshake.
	void async_connect(const Udp::endpoint& remote, ConnHandler handler);
	template <class CompletionToken>
	auto async_connect(const Udp::endpoint& remote, CompletionToken&& token) {
		return boost::asio::async_initiate<CompletionToken, void(boost::system::error_code)>(
			[this, remote](auto handler) {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_connect(remote, ConnHandler([completion](boost::system::error_code error) mutable {
					(*completion)(error);
				}));
			},
			token);
	}

	// The caller owns the memory referenced by message and must keep it alive until
	// completion. Success means every initial KCP fragment's UDP send succeeded;
	// this does not wait for peer acknowledgement.
	void async_send(boost::asio::const_buffer buffer, SendHandler handler);
	template <class CompletionToken>
	auto async_send(boost::asio::const_buffer buffer, CompletionToken&& token) {
		return boost::asio::async_initiate<CompletionToken,
			void(boost::system::error_code, std::size_t)>(
			[this, buffer](auto handler) mutable {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_send(buffer, SendHandler([completion](boost::system::error_code error, std::size_t size) mutable {
					(*completion)(error, size);
				}));
			},
			token);
	}
	// Receives one complete KCP message into caller-owned storage. The buffer must
	// remain valid until completion. If it is too small, message_size is returned
	// with zero bytes and the message remains queued for a larger receive buffer.
	void async_receive(boost::asio::mutable_buffer buffer, ReceiveHandler handler);
	template <class CompletionToken>
	auto async_receive(boost::asio::mutable_buffer buffer, CompletionToken&& token) {
		return boost::asio::async_initiate<CompletionToken,
			void(boost::system::error_code, std::size_t)>(
			[this, buffer](auto handler) {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_receive(buffer, ReceiveHandler([completion](boost::system::error_code error, std::size_t size) mutable {
					(*completion)(error, size);
				}));
			},
			token);
	}
	void				 close();
	bool				 is_open() const noexcept;
	const Udp::endpoint& remote_endpoint() const noexcept;

private:
	explicit KcpSocket(std::shared_ptr<detail::KcpSocketState> state);
	std::shared_ptr<detail::KcpSocketState> state_;
	friend struct detail::KcpListenerState;
};

} // namespace net
