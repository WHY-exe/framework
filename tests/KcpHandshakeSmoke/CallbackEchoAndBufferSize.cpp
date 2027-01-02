#include "Net/Kcp/KcpListener.h"

#include <boost/asio/io_context.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>

using namespace std::chrono_literals;

bool CallbackEchoAndBufferSize() {
	boost::asio::io_context context;
	auto					listener_result = net::KcpListener::Listen(context,
						   { boost::asio::ip::address_v4::loopback(), 0 });
	if (!listener_result) {
		return false;
	}
	auto listener	   = std::move(*listener_result);
	auto client_result = net::KcpSocket::Make(context, 0x11223344);
	if (!client_result) {
		return false;
	}
	auto					  client = std::move(*client_result);
	const std::array<char, 3> payload{ 'k', 'c', 'p' };
	const std::array<char, 3> expected{ 'k', 'c', 'p' };
	std::array<char, 1>		  too_small{};
	std::array<char, 8>		  peer_buffer{};
	std::array<char, 8>		  client_buffer{};
	bool					  done			   = false;
	bool					  ok			   = true;
	bool					  client_send_done = false;
	bool					  peer_send_done   = false;

	listener.async_accept([&](const boost::system::error_code& error, net::KcpSocket socket) {
		if (error) {
			ok = false;
			return;
		}
		auto peer = std::make_shared<net::KcpSocket>(std::move(socket));
		peer->async_receive(boost::asio::buffer(too_small),
			[peer, &ok, &peer_buffer, &peer_send_done, &expected](const boost::system::error_code& receive_error,
				std::size_t																		   received) {
				if (receive_error != boost::system::errc::make_error_code(boost::system::errc::message_size) || received != 0) {
					ok = false;
					return;
				}
				peer->async_receive(boost::asio::buffer(peer_buffer),
					[peer, &ok, &peer_buffer, &peer_send_done, &expected](const boost::system::error_code& retry_error,
						std::size_t																		   retry_size) {
						if (retry_error || retry_size != expected.size() ||
							!std::equal(expected.begin(), expected.end(), peer_buffer.begin())) {
							ok = false;
							return;
						}
						peer->async_send(boost::asio::buffer(peer_buffer.data(), retry_size),
							[peer, &ok, &peer_send_done](const boost::system::error_code& send_error,
								std::size_t												  sent) {
								(void)peer;
								ok			   = ok && !send_error && sent == 3;
								peer_send_done = true;
							});
					});
			});
	});

	client.async_connect(listener.local_endpoint(), [&](const boost::system::error_code& error) {
		if (error) {
			ok	 = false;
			done = true;
			return;
		}
		client.async_receive(boost::asio::buffer(client_buffer),
			[&](const boost::system::error_code& receive_error, std::size_t received) {
				ok = ok && !receive_error && received == payload.size() &&
					std::equal(payload.begin(), payload.end(), client_buffer.begin());
				done = true;
			});
		client.async_send(boost::asio::buffer(payload),
			[&](const boost::system::error_code& send_error, std::size_t sent) {
				ok				 = ok && !send_error && sent == payload.size();
				client_send_done = true;
			});
	});

	context.run_for(2s);
	return done && ok && client_send_done && peer_send_done;
}
