#include "KcpPacketPipeline.h"

#include <limits>
#include <memory>
#include <utility>

namespace net::detail {

KcpPacketPipeline::KcpPacketPipeline(std::size_t dataShards, std::size_t parityShards)
	: fec_(dataShards, parityShards) {}

bool KcpPacketPipeline::Input(ikcpcb* kcp, const char* data, std::size_t size,
	std::uint32_t now, const UpdateHandler& update, const ErrorHandler& onError) {
	if (!kcp) {
		return false;
	}
	if (!fec_.IsFecPacket(data, size)) {
		return InputKcp(kcp, data, size, update);
	}

	const auto result = fec_.Decode(data, size, now,
		[this, kcp, &update](const std::uint8_t* packet, std::size_t packetSize) {
			InputKcp(kcp, reinterpret_cast<const char*>(packet), packetSize, update);
			return 0;
		});
	if (result < 0) {
		onError(boost::system::errc::make_error_code(boost::system::errc::io_error));
	}
	return result == 0;
}

bool KcpPacketPipeline::InputKcp(ikcpcb* kcp, const char* data, std::size_t size,
	const UpdateHandler& update) {
	if (size > static_cast<std::size_t>(std::numeric_limits<long>::max())) {
		return false;
	}
	const bool accepted = ikcp_input(kcp, data, static_cast<long>(size)) == 0;
	if (accepted) {
		update();
	}
	return accepted;
}

void KcpPacketPipeline::HandleOutput(ikcpcb* kcp, const char* data, std::size_t size,
	KcpSendQueue& sendQueue, const OutputHandler& output,
	const SendCompletion& complete, const ErrorHandler& onError) {
	if (!kcp || !output) {
		return;
	}

	auto	   operations = sendQueue.TrackOutput(data, size, kcp->snd_una);
	auto	   pending	  = std::make_shared<std::vector<Operation>>(std::move(operations));
	const auto result	  = fec_.Encode(data, size,
			[output, complete, pending](const std::uint8_t* packet, std::size_t packetSize) {
			for (const auto& operation : *pending) {
				++operation->pending_datagrams;
			}
			output(reinterpret_cast<const char*>(packet), packetSize,
					[complete, pending](const boost::system::error_code& error) {
					complete(*pending, error);
				});
			return 0;
		});
	if (result != 0) {
		const auto error = boost::system::errc::make_error_code(boost::system::errc::io_error);
		complete(*pending, error);
		onError(error);
	}
}

} // namespace net::detail
