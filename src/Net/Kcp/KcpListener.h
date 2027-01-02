#pragma once

#include "KcpSocket.h"

#include <boost/asio/async_result.hpp>

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace net {
// UDP KCP listener. Each remote endpoint is multiplexed to one KCP session;
// the conversation ID is learned from its first valid KCP packet. async_accept
// completes only after the mandatory KCP handshake, not on the first datagram.
class KcpListener {
public:
	using Udp			= boost::asio::ip::udp;
	using Executor		= KcpSocket::Executor;
	using AcceptHandler = std::function<void(boost::system::error_code, KcpSocket)>;

	// With TLS PSK configured, accept completes only after the peer proves the
	// shared key. Without TLS PSK, KCP's transport handshake is not authentication.
	static Result<KcpListener> Listen(boost::asio::io_context& context,
		const Udp::endpoint& local, KcpOptions options = {});
	static Result<KcpListener> Listen(const Executor& executor,
		const Udp::endpoint& local, KcpOptions options = {});

	KcpListener() = default;
	~KcpListener();
	KcpListener(KcpListener&& other) noexcept;
	KcpListener& operator=(KcpListener&& other) noexcept;
	KcpListener(const KcpListener&)			   = delete;
	KcpListener& operator=(const KcpListener&) = delete;

	void async_accept(AcceptHandler handler);
	template <class CompletionToken>
	auto async_accept(CompletionToken&& token) {
		return boost::asio::async_initiate<CompletionToken,
			void(boost::system::error_code, KcpSocket)>(
			[this](auto handler) {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_accept(AcceptHandler([completion](boost::system::error_code error, KcpSocket socket) mutable {
					(*completion)(error, std::move(socket));
				}));
			},
			token);
	}
	template <class CompletionToken>
	auto async_accept(KcpSocket& peer, CompletionToken&& token) {
		return boost::asio::async_initiate<CompletionToken,
			void(boost::system::error_code)>(
			[this, &peer](auto handler) {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_accept(AcceptHandler([completion, &peer](boost::system::error_code error, KcpSocket accepted) mutable {
					if (!error) {
						peer = std::move(accepted);
					}
					(*completion)(error);
				}));
			},
			token);
	}
	void		  close();
	bool		  is_open() const noexcept;
	Udp::endpoint local_endpoint() const;

private:
	explicit KcpListener(std::shared_ptr<detail::KcpListenerState> state);
	std::shared_ptr<detail::KcpListenerState> state_;
};
} // namespace net
