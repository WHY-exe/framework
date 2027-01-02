#pragma once

#include "../KcpSocket.h"

#include <boost/system/error_code.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <vector>

namespace net::detail {

struct KcpSendOperation {
	KcpSocket::SendHandler handler;
	std::size_t			   bytes			  = 0;
	std::size_t			   segments_remaining = 0;
	std::size_t			   pending_datagrams  = 0;
	bool				   completed		  = false;
};

class KcpSendQueue {
public:
	using Operation = std::shared_ptr<KcpSendOperation>;

	Operation			   Enqueue(KcpSocket::SendHandler handler, std::size_t bytes, std::size_t segments);
	void				   IgnoreNextSegments(std::size_t segments);
	std::vector<Operation> TrackOutput(const char* data, std::size_t size, std::uint32_t sndUna);
	void				   CompleteOutput(const std::vector<Operation>& operations, const boost::system::error_code& error);
	void				   FailAll(const boost::system::error_code& error);

private:
	void CompleteSend(const Operation& operation, const boost::system::error_code& error);

	std::deque<Operation>									 operations_;
	std::map<std::uint32_t, std::weak_ptr<KcpSendOperation>> sentSegments_;
	std::size_t												 ignoredSegments_ = 0;
};

} // namespace net::detail
