#include "KcpReceiveQueue.h"
#include "../../details/InvokeHandler.h"

#include <utility>

namespace net::detail {

void KcpReceiveQueue::Enqueue(boost::asio::mutable_buffer buffer,
	KcpSocket::ReceiveHandler							  handler) {
	operations_.push_back({ buffer, std::move(handler) });
}

void KcpReceiveQueue::CompleteFront(const boost::system::error_code& error, std::size_t bytes) {
	if (operations_.empty()) {
		return;
	}
	auto handler = std::move(operations_.front().handler);
	operations_.pop_front();
	InvokeHandler(handler, error, bytes);
}

void KcpReceiveQueue::FailAll(const boost::system::error_code& error) {
	auto pending = std::move(operations_);
	operations_.clear();
	for (auto& operation : pending) {
		InvokeHandler(operation.handler, error, 0);
	}
}
} // namespace net::detail
