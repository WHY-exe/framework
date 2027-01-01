#pragma once

#include "../KcpSocket.h"

#include <boost/asio/buffer.hpp>
#include <boost/system/error_code.hpp>

#include <cstddef>
#include <deque>

namespace net::detail {

struct KcpReceiveOperation {
	boost::asio::mutable_buffer buffer;
	KcpSocket::ReceiveHandler	handler;
};

class KcpReceiveQueue {
public:
	bool					   empty() const noexcept { return operations_.empty(); }
	const KcpReceiveOperation& front() const { return operations_.front(); }
	void					   Enqueue(boost::asio::mutable_buffer buffer, KcpSocket::ReceiveHandler handler);
	void					   CompleteFront(const boost::system::error_code& error, std::size_t bytes);
	void					   FailAll(const boost::system::error_code& error);

private:
	std::deque<KcpReceiveOperation> operations_;
};

} // namespace net::detail
