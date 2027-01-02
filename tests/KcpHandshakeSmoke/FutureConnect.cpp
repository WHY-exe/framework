#include "Net/Kcp/KcpListener.h"

#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

#include <chrono>
#include <future>

using namespace std::chrono_literals;
using Udp = boost::asio::ip::udp;

bool FutureConnect() {
	boost::asio::io_context context;
	auto					options = net::KcpOptions{};
	options.fecDataShards			= 2;
	options.fecParityShards			= 1;
	auto listener_result			= net::KcpListener::Listen(context,
				   { boost::asio::ip::address_v4::loopback(), 0 }, options);
	if (!listener_result) {
		return false;
	}
	auto listener	   = std::move(*listener_result);
	auto client_result = net::KcpSocket::Make(context, 0x22334455, options);
	if (!client_result) {
		return false;
	}
	auto client	   = std::move(*client_result);
	auto accepted  = listener.async_accept(boost::asio::use_future);
	auto connected = client.async_connect(listener.local_endpoint(), boost::asio::use_future);
	context.run_for(2s);
	if (accepted.wait_for(0s) != std::future_status::ready ||
		connected.wait_for(0s) != std::future_status::ready) {
		return false;
	}
	try {
		connected.get();
		auto peer = accepted.get();
		peer.close();
		return true;
	} catch (...) {
		return false;
	}
}
