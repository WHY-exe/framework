#pragma once

#include "KcpFec.h"
#include "KcpSendQueue.h"

#include <ikcp.h>

#include <boost/system/error_code.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace net::detail {

class KcpPacketPipeline {
public:
	using Operation		   = KcpSendQueue::Operation;
	using OutputCompletion = std::function<void(boost::system::error_code)>;
	using OutputHandler	   = std::function<void(const char*, std::size_t, OutputCompletion)>;
	using UpdateHandler	   = std::function<void()>;
	using ErrorHandler	   = std::function<void(const boost::system::error_code&)>;
	using SendCompletion   = std::function<void(
		  const std::vector<Operation>&, const boost::system::error_code&)>;

	KcpPacketPipeline(std::size_t dataShards, std::size_t parityShards);

	bool IsValid() const noexcept { return fec_.IsValid(); }

	bool Input(ikcpcb* kcp, const char* data, std::size_t size, std::uint32_t now,
		const UpdateHandler& update, const ErrorHandler& onError);
	void HandleOutput(ikcpcb* kcp, const char* data, std::size_t size,
		KcpSendQueue& sendQueue, const OutputHandler& output,
		const SendCompletion& complete, const ErrorHandler& onError);

private:
	bool InputKcp(ikcpcb* kcp, const char* data, std::size_t size,
		const UpdateHandler& update);

	KcpFec fec_;
};

} // namespace net::detail
