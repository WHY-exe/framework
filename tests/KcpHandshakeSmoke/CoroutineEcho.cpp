#include "Net/Kcp/KcpListener.h"

#include <boost/asio/io_context.hpp>
#include <boost/asio/spawn.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>

using namespace std::chrono_literals;

bool CoroutineEcho() {
	boost::asio::io_context context;
	auto					listener_result = net::KcpListener::Listen(context,
						   { boost::asio::ip::address_v4::loopback(), 0 });
	if (!listener_result) {
		return false;
	}
	auto listener	   = std::move(*listener_result);
	auto client_result = net::KcpSocket::Make(context, 0x44556677);
	if (!client_result) {
		return false;
	}
	auto					  client = std::move(*client_result);
	const std::array<char, 2> payload{ 'c', 'o' };
	std::array<char, 8>		  peer_buffer{};
	std::array<char, 8>		  client_buffer{};
	bool					  done = false;
	bool					  ok   = true;
	listener.async_accept([&](const boost::system::error_code& error, net::KcpSocket socket) {
		if (error) {
			ok = false;
			return;
		}
		auto peer = std::make_shared<net::KcpSocket>(std::move(socket));
		peer->async_receive(boost::asio::buffer(peer_buffer),
			[peer, &ok, &peer_buffer](const boost::system::error_code& receive_error,
				std::size_t											   received) {
				if (receive_error || received != 2) {
					ok = false;
					return;
				}
				peer->async_send(boost::asio::buffer(peer_buffer.data(), received),
					[peer, &ok](const boost::system::error_code& send_error, std::size_t sent) {
						(void)peer;
						ok = ok && !send_error && sent == 2;
					});
			});
	});

	boost::asio::spawn(context, [&](const boost::asio::yield_context& yield) {
		boost::system::error_code error;
		client.async_connect(listener.local_endpoint(), yield[error]);
		if (error) {
			ok	 = false;
			done = true;
			return;
		}
		client.async_send(boost::asio::buffer(payload), yield[error]);
		if (error) {
			ok	 = false;
			done = true;
			return;
		}
		const auto received = client.async_receive(boost::asio::buffer(client_buffer), yield[error]);
		ok					= ok && !error && received == payload.size() &&
			std::equal(payload.begin(), payload.end(), client_buffer.begin());
		done = true;
	});

	context.run_for(2s);
	return done && ok;
}
