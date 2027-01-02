#include "Net/Kcp/KcpListener.h"

#include <boost/asio/io_context.hpp>

#include <chrono>

using namespace std::chrono_literals;
using Udp = boost::asio::ip::udp;

bool HandshakeTimeout() {
	boost::asio::io_context context;
	Udp::socket				sink(context, { boost::asio::ip::address_v4::loopback(), 0 });
	auto					options = net::KcpOptions{};
	options.handshakeTimeoutMs		= 150;
	auto client_result				= net::KcpSocket::Make(context, 0x33445566, options);
	if (!client_result) {
		return false;
	}
	auto					  client = std::move(*client_result);
	boost::system::error_code early_send;
	boost::system::error_code connect_error;
	client.async_send(boost::asio::buffer("x", 1),
		[&](const boost::system::error_code& error, std::size_t) { early_send = error; });
	client.async_connect(sink.local_endpoint(),
		[&](const boost::system::error_code& error) { connect_error = error; });
	context.run_for(1s);
	return early_send == boost::asio::error::not_connected &&
		connect_error == boost::asio::error::timed_out;
}
