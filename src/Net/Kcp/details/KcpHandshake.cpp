#include "KcpHandshake.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <utility>

namespace net::detail {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::array<std::uint8_t, 4> k_handshake_magic{ 'K', 'C', 'P', '1' };
constexpr std::uint8_t				  k_hello		   = 1;
constexpr std::uint8_t				  k_challenge	   = 2;
constexpr std::uint8_t				  k_confirm		   = 3;
constexpr std::uint8_t				  k_ready		   = 4;
constexpr std::size_t				  k_handshake_size = 13;

boost::system::error_code ProtocolErrorCode() {
	return boost::system::errc::make_error_code(boost::system::errc::protocol_error);
}
} // namespace

KcpHandshake::KcpHandshake(bool clientSide, SendHandler send, TimeoutHandler startTimeout,
	CloseHandler close, EstablishedHandler established)
	: clientSide_(clientSide)
	, send_(std::move(send))
	, startTimeout_(std::move(startTimeout))
	, close_(std::move(close))
	, established_(std::move(established)) {}

void KcpHandshake::Begin(std::uint32_t conversation) {
	if (started_) {
		return;
	}
	started_ = true;
	static std::atomic_uint64_t nonce_sequence{ 1 };
	nonce_ = static_cast<std::uint64_t>(Clock::now().time_since_epoch().count()) ^
		(nonce_sequence.fetch_add(1, std::memory_order_relaxed) << 1U) ^ conversation;
	nonceKnown_ = true;
	if (startTimeout_) {
		startTimeout_();
	}
	Send(k_hello);
}

void KcpHandshake::Send(std::uint8_t type) const {
	if (!send_) {
		return;
	}
	std::vector<std::uint8_t> message(k_handshake_size);
	std::copy(k_handshake_magic.begin(), k_handshake_magic.end(), message.begin());
	message[4] = type;
	for (std::size_t i = 0; i < sizeof(nonce_); ++i) {
		message[5 + i] = static_cast<std::uint8_t>(nonce_ >> (i * 8U));
	}
	send_(message);
}

void KcpHandshake::Handle(const std::vector<std::uint8_t>& message) {
	if (message.size() != k_handshake_size ||
		!std::equal(k_handshake_magic.begin(), k_handshake_magic.end(), message.begin())) {
		ProtocolError();
		return;
	}
	const auto	  type	= message[4];
	std::uint64_t nonce = 0;
	for (std::size_t i = 0; i < sizeof(nonce); ++i) {
		nonce |= static_cast<std::uint64_t>(message[5 + i]) << (i * 8U);
	}

	if (clientSide_) {
		if (!started_ || nonce != nonce_) {
			ProtocolError();
			return;
		}
		if (type == k_challenge) {
			Send(k_confirm);
		} else if (type == k_ready) {
			Establish();
		} else {
			ProtocolError();
		}
		return;
	}

	if (type == k_hello) {
		if (!nonceKnown_) {
			nonce_		= nonce;
			nonceKnown_ = true;
			if (startTimeout_) {
				startTimeout_();
			}
		}
		if (nonce_ == nonce) {
			Send(k_challenge);
		}
	} else if (type == k_confirm && nonceKnown_ && nonce == nonce_) {
		Establish();
		Send(k_ready);
	} else {
		ProtocolError();
	}
}

void KcpHandshake::ProtocolError() const {
	if (close_) {
		close_(ProtocolErrorCode());
	}
}

void KcpHandshake::Establish() const {
	if (established_) {
		established_();
	}
}
} // namespace net::detail
