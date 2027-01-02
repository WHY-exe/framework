#include "KcpSendQueue.h"
#include "../../details/InvokeHandler.h"

#include <algorithm>
#include <utility>

namespace net::detail {

KcpSendQueue::Operation KcpSendQueue::Enqueue(KcpSocket::SendHandler handler,
	std::size_t bytes, std::size_t segments) {
	auto operation				  = std::make_shared<KcpSendOperation>();
	operation->handler			  = std::move(handler);
	operation->bytes			  = bytes;
	operation->segments_remaining = std::max<std::size_t>(1, segments);
	operations_.push_back(operation);
	return operation;
}

void KcpSendQueue::IgnoreNextSegments(std::size_t segments) {
	ignoredSegments_ += segments;
}

std::vector<KcpSendQueue::Operation> KcpSendQueue::TrackOutput(
	const char* data, std::size_t size, std::uint32_t sndUna) {
	for (auto it = sentSegments_.begin(); it != sentSegments_.end();) {
		if (static_cast<std::int32_t>(it->first - sndUna) < 0) {
			it = sentSegments_.erase(it);
		} else {
			++it;
		}
	}
	// KCP output consists of 24-byte segment headers. Track first transmissions
	// by sequence number so each async_send completes after all of its fragments'
	// local UDP sends finish; repeated sequence numbers are retransmissions.
	// Untracked KCP/TLS handshake messages reserve sequence slots as well.
	auto read_u32 = [](const char* bytes) {
		return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[0])) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[1])) << 8U) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[2])) << 16U) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[3])) << 24U);
	};
	constexpr std::size_t  k_segment_header_size = 24;
	constexpr std::uint8_t k_push_command		 = 81;
	std::vector<Operation> result;
	std::size_t			   offset = 0;
	while (size - offset >= k_segment_header_size) {
		const auto* segment		 = data + offset;
		const auto	segment_size = static_cast<std::size_t>(read_u32(segment + 20));
		if (segment_size > size - offset - k_segment_header_size) {
			break;
		}
		if (static_cast<std::uint8_t>(segment[4]) == k_push_command) {
			const auto sequence = read_u32(segment + 12);
			auto	   sent		= sentSegments_.find(sequence);
			Operation  operation;
			if (sent != sentSegments_.end()) {
				operation = sent->second.lock();
			} else if (ignoredSegments_ != 0) {
				--ignoredSegments_;
				sentSegments_.emplace(sequence, Operation{});
			} else {
				auto pending = std::find_if(operations_.begin(), operations_.end(),
					[](const auto& candidate) {
						return !candidate->completed && candidate->segments_remaining != 0;
					});
				if (pending != operations_.end()) {
					operation = *pending;
					--operation->segments_remaining;
					sentSegments_.emplace(sequence, operation);
				}
			}
			if (operation && !operation->completed &&
				std::find(result.begin(), result.end(), operation) == result.end()) {
				result.push_back(std::move(operation));
			}
		}
		offset += k_segment_header_size + segment_size;
	}
	return result;
}

void KcpSendQueue::CompleteOutput(const std::vector<Operation>& operations,
	const boost::system::error_code&							error) {
	if (error) {
		for (const auto& operation : operations) {
			CompleteSend(operation, error);
		}
		return;
	}
	for (const auto& operation : operations) {
		if (operation->completed || operation->pending_datagrams == 0) {
			continue;
		}
		--operation->pending_datagrams;
		if (operation->segments_remaining == 0 && operation->pending_datagrams == 0) {
			CompleteSend(operation, {});
		}
	}
}

void KcpSendQueue::FailAll(const boost::system::error_code& error) {
	auto pending = std::move(operations_);
	operations_.clear();
	sentSegments_.clear();
	ignoredSegments_ = 0;
	for (const auto& operation : pending) {
		CompleteSend(operation, error);
	}
}

void KcpSendQueue::CompleteSend(const Operation& operation, const boost::system::error_code& error) {
	if (operation->completed) {
		return;
	}
	operation->completed = true;
	auto pending		 = std::find(operations_.begin(), operations_.end(), operation);
	if (pending != operations_.end()) {
		operations_.erase(pending);
	}
	auto handler = std::move(operation->handler);
	InvokeHandler(handler, error, error ? 0 : operation->bytes);
}
} // namespace net::detail
