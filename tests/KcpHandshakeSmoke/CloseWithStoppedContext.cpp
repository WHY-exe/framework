#include "Net/Kcp/KcpListener.h"

#include <boost/asio/io_context.hpp>

bool CloseWithStoppedContext() {
	boost::asio::io_context context;
	auto					listener_result = net::KcpListener::Listen(context,
						   { boost::asio::ip::address_v4::loopback(), 0 });
	if (!listener_result) {
		return false;
	}
	auto listener	   = std::move(*listener_result);
	auto socket_result = net::KcpSocket::Make(context, 0x66778899);
	if (!socket_result) {
		context.stop();
		listener.close();
		return false;
	}
	auto socket = std::move(*socket_result);

	context.stop();
	socket.close();
	listener.close();
	return !socket.is_open() && !listener.is_open();
}
