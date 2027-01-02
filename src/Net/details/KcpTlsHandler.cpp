#include "KcpTlsHandler.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace net::detail {
namespace {
constexpr std::size_t k_message_header_size = 4;
constexpr std::size_t k_tls_chunk_size		= 16 * 1024;
} // namespace

bool KcpTlsHandler::Initialize(bool clientSide, const std::string& identity,
	const std::string& psk, std::size_t maxMessageSize, PacketSender packetSender,
	ReadyHandler readyHandler) {
	maxMessageSize_ = maxMessageSize;
	packetSender_	= std::move(packetSender);
	readyHandler_	= std::move(readyHandler);
	return packetSender_ && readyHandler_ && session_.Initialize(clientSide, identity, psk);
}

bool KcpTlsHandler::StartHandshake() {
	std::vector<Packet> output;
	const auto			result = session_.StartHandshake(output);
	if (result == HandshakeResult::error || !packetSender_(output, nullptr)) {
		return false;
	}
	if (result == HandshakeResult::complete) {
		NotifyReady();
	}
	return true;
}

bool KcpTlsHandler::DecodeMessages(const std::vector<std::uint8_t>& plaintext) {
	plaintextBuffer_.insert(plaintextBuffer_.end(), plaintext.begin(), plaintext.end());
	std::size_t consumed = 0;
	while (plaintextBuffer_.size() - consumed >= k_message_header_size) {
		const auto*		  frame = plaintextBuffer_.data() + consumed;
		const std::size_t message_size =
			(static_cast<std::size_t>(frame[0]) << 24U) |
			(static_cast<std::size_t>(frame[1]) << 16U) |
			(static_cast<std::size_t>(frame[2]) << 8U) |
			static_cast<std::size_t>(frame[3]);
		if (message_size > maxMessageSize_) {
			return false;
		}
		if (plaintextBuffer_.size() - consumed - k_message_header_size < message_size) {
			break;
		}
		const auto begin = plaintextBuffer_.begin() +
			static_cast<std::ptrdiff_t>(consumed + k_message_header_size);
		messages_.emplace_back(begin, begin + static_cast<std::ptrdiff_t>(message_size));
		consumed += k_message_header_size + message_size;
	}
	if (consumed != 0) {
		plaintextBuffer_.erase(plaintextBuffer_.begin(),
			plaintextBuffer_.begin() + static_cast<std::ptrdiff_t>(consumed));
	}
	return true;
}

bool KcpTlsHandler::ReceiveMessage(const std::uint8_t* data, std::size_t size) {
	std::vector<Packet>		  output;
	std::vector<std::uint8_t> plaintext;
	if (!session_.Receive(data, size, output, plaintext) ||
		!packetSender_(output, nullptr) || !DecodeMessages(plaintext)) {
		return false;
	}
	if (session_.IsHandshakeComplete()) {
		NotifyReady();
	}
	return true;
}

bool KcpTlsHandler::WriteMessage(const std::uint8_t* data, std::size_t size,
	std::size_t& segmentCount) {
	segmentCount = 0;
	Packet	   frame(size + k_message_header_size);
	const auto length = static_cast<std::uint32_t>(size);
	frame[0]		  = static_cast<std::uint8_t>(length >> 24U);
	frame[1]		  = static_cast<std::uint8_t>(length >> 16U);
	frame[2]		  = static_cast<std::uint8_t>(length >> 8U);
	frame[3]		  = static_cast<std::uint8_t>(length);
	if (size != 0) {
		std::copy(data, data + size, frame.begin() + k_message_header_size);
	}

	std::size_t			offset = 0;
	std::vector<Packet> output;
	while (offset < frame.size()) {
		const auto			chunk = std::min(k_tls_chunk_size, frame.size() - offset);
		std::vector<Packet> encrypted;
		if (!session_.Write(frame.data() + offset, chunk, encrypted)) {
			return false;
		}
		output.insert(output.end(),
			std::make_move_iterator(encrypted.begin()), std::make_move_iterator(encrypted.end()));
		offset += chunk;
	}
	return packetSender_(output, &segmentCount) && segmentCount != 0;
}

void KcpTlsHandler::DeliverMessages(KcpReceiveQueue& receiveQueue) {
	while (!receiveQueue.empty() && !messages_.empty()) {
		const auto& message	  = messages_.front();
		const auto& operation = receiveQueue.front();
		if (message.size() > operation.buffer.size()) {
			receiveQueue.CompleteFront(
				boost::system::errc::make_error_code(boost::system::errc::message_size), 0);
			continue;
		}
		if (!message.empty()) {
			std::memcpy(operation.buffer.data(), message.data(), message.size());
		}
		const auto size = message.size();
		messages_.pop_front();
		receiveQueue.CompleteFront({}, size);
	}
}

void KcpTlsHandler::NotifyReady() {
	if (!readyNotified_) {
		readyNotified_ = true;
		readyHandler_();
	}
}

} // namespace net::detail
