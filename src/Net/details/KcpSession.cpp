#include "KcpState.h"

#include <boost/asio/bind_executor.hpp>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace net::detail {
namespace {
using Clock												 = std::chrono::steady_clock;
constexpr std::size_t				  k_max_message_size = 255U * (1400U - 24U);
constexpr std::array<std::uint8_t, 4> k_handshake_magic{ 'K', 'C', 'P', '1' };
constexpr std::uint8_t				  k_hello		   = 1;
constexpr std::uint8_t				  k_challenge	   = 2;
constexpr std::uint8_t				  k_confirm		   = 3;
constexpr std::uint8_t				  k_ready		   = 4;
constexpr std::size_t				  k_handshake_size = 13;

IUINT32 CurrentMilliseconds() {
	static const auto start	  = Clock::now();
	const auto		  elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
	return static_cast<IUINT32>(elapsed);
}

void NotifyPendingReceives(const std::shared_ptr<KcpSocketState>& state,
	const boost::system::error_code&							  error) {
	auto pending = std::move(state->receiveOperations);
	state->receiveOperations.clear();
	for (auto& operation : pending) {
		if (operation.handler) {
			operation.handler(error, 0);
		}
	}
}
} // namespace

bool ValidKcpOptions(const KcpOptions& options) {
	return options.maxSessions != 0 && options.maxMessageSize != 0 &&
		options.maxMessageSize <= k_max_message_size && options.updateIntervalMs >= 10 &&
		options.updateIntervalMs <= 5000 && options.sendWindow > 0 && options.receiveWindow > 0 &&
		options.handshakeTimeoutMs >= 100 && options.handshakeTimeoutMs <= 60000;
}

void ConfigureKcp(const std::shared_ptr<KcpSocketState>& state) {
	state->kcp = ikcp_create(state->conversation, state.get());
	if (!state->kcp) {
		return;
	}
	ikcp_setoutput(state->kcp, [](const char* data, int size, ikcpcb*, void* user) {
		auto* socket = static_cast<KcpSocketState*>(user);
		socket->HandleKcpOutput(data, static_cast<std::size_t>(size));
		return 0;
	});
	ikcp_nodelay(state->kcp, state->options.nodelay, state->options.updateIntervalMs,
		state->options.fastResend, state->options.disableCongestionControl);
	ikcp_wndsize(state->kcp, state->options.sendWindow, state->options.receiveWindow);
}

KcpSocketState::KcpSocketState(KcpExecutor executor_, std::uint32_t conversation_,
	KcpOptions options_, bool clientSide_)
	: executor(std::move(executor_))
	, timer(executor)
	, handshakeTimer(executor)
	, conversation(conversation_)
	, options(options_)
	, clientSide(clientSide_)
	, handshakeStarted(!clientSide_) {}

KcpSocketState::~KcpSocketState() {
	if (kcp) {
		ikcp_release(kcp);
	}
}

void KcpSocketState::StartUpdate() {
	if (!open.load()) {
		return;
	}
	timer.expires_after(std::chrono::milliseconds(options.updateIntervalMs));
	std::weak_ptr<KcpSocketState> weak = shared_from_this();
	timer.async_wait(boost::asio::bind_executor(executor, [weak](const boost::system::error_code& error) {
		if (error) {
			return;
		}
		if (auto state = weak.lock(); state && state->open.load()) {
			state->Update();
			state->StartUpdate();
		}
	}));
}

void KcpSocketState::BeginConnect(ConnectHandler handler) {
	if (!open.load() || !kcp || !transportReady) {
		if (handler) {
			handler(closeReason ? closeReason : boost::asio::error::not_connected);
		}
		return;
	}
	if (!clientSide) {
		if (handler) {
			handler(boost::asio::error::not_connected);
		}
		return;
	}
	if (established) {
		if (handler) {
			handler(boost::asio::error::already_connected);
		}
		return;
	}
	if (handshakeStarted) {
		if (handler) {
			handler(boost::system::errc::make_error_code(boost::system::errc::operation_in_progress));
		}
		return;
	}
	handshakeStarted = true;
	if (handler) {
		connectHandler = std::move(handler);
	}
	static std::atomic_uint64_t nonce_sequence{ 1 };
	handshakeNonce = static_cast<std::uint64_t>(Clock::now().time_since_epoch().count()) ^
		(nonce_sequence.fetch_add(1, std::memory_order_relaxed) << 1U) ^ conversation;
	handshakeNonceKnown = true;
	StartHandshakeTimeout();
	SendHandshakeMessage(k_hello);
	if (open.load()) {
		Update();
	}
}

void KcpSocketState::StartHandshakeTimeout() {
	if (!open.load() || established) {
		return;
	}
	handshakeTimer.expires_after(std::chrono::milliseconds(options.handshakeTimeoutMs));
	std::weak_ptr<KcpSocketState> weak = shared_from_this();
	handshakeTimer.async_wait(boost::asio::bind_executor(executor,
		[weak](const boost::system::error_code& error) {
			if (!error) {
				if (auto state = weak.lock(); state && state->open.load() && !state->established) {
					state->Close(boost::asio::error::timed_out);
				}
			}
		}));
}

void KcpSocketState::SendHandshakeMessage(std::uint8_t type) {
	if (!open.load() || !kcp) {
		return;
	}
	std::vector<std::uint8_t> message(k_handshake_size);
	std::copy(k_handshake_magic.begin(), k_handshake_magic.end(), message.begin());
	message[4] = type;
	for (std::size_t i = 0; i < sizeof(handshakeNonce); ++i) {
		message[5 + i] = static_cast<std::uint8_t>(handshakeNonce >> (i * 8U));
	}
	if (ikcp_send(kcp, reinterpret_cast<const char*>(message.data()),
			static_cast<int>(message.size())) < 0) {
		Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
	}
}

void KcpSocketState::HandleHandshakeMessage(const std::vector<std::uint8_t>& message) {
	if (message.size() != k_handshake_size ||
		!std::equal(k_handshake_magic.begin(), k_handshake_magic.end(), message.begin())) {
		Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
		return;
	}
	const auto	  type	= message[4];
	std::uint64_t nonce = 0;
	for (std::size_t i = 0; i < sizeof(nonce); ++i) {
		nonce |= static_cast<std::uint64_t>(message[5 + i]) << (i * 8U);
	}

	if (clientSide) {
		if (!handshakeStarted || nonce != handshakeNonce) {
			Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
			return;
		}
		if (type == k_challenge) {
			SendHandshakeMessage(k_confirm);
		} else if (type == k_ready) {
			Establish();
		} else {
			Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
		}
		return;
	}

	if (type == k_hello) {
		if (!handshakeNonceKnown) {
			handshakeNonce		= nonce;
			handshakeNonceKnown = true;
			StartHandshakeTimeout();
		}
		if (handshakeNonce == nonce) {
			SendHandshakeMessage(k_challenge);
		}
	} else if (type == k_confirm && handshakeNonceKnown && nonce == handshakeNonce) {
		Establish();
		if (open.load()) {
			SendHandshakeMessage(k_ready);
		}
	} else {
		Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
	}
}

void KcpSocketState::Establish() {
	if (established || !open.load()) {
		return;
	}
	established = true;
	boost::system::error_code ignored;
	handshakeTimer.cancel(ignored);
	if (clientSide) {
		auto handler = std::move(connectHandler);
		if (handler) {
			handler({});
		}
	} else if (onEstablished) {
		auto callback = std::move(onEstablished);
		callback(shared_from_this());
	}
}

void KcpSocketState::StartClientReceive() {
	auto self = shared_from_this();
	socket->async_receive(boost::asio::buffer(receiveBuffer), boost::asio::bind_executor(executor, [self](const boost::system::error_code& error, std::size_t size) {
		if (!self->open.load()) {
			return;
		}
		if (error) {
			if (error != boost::asio::error::operation_aborted) {
				self->Close(error);
			}
			return;
		}
		self->Input(self->receiveBuffer.data(), size);
		if (self->open.load()) {
			self->StartClientReceive();
		}
	}));
}

void KcpSocketState::Update() {
	if (!open.load() || !kcp) {
		return;
	}
	ikcp_update(kcp, CurrentMilliseconds());
	DrainMessages();
}

void KcpSocketState::DrainMessages() {
	while (open.load() && kcp) {
		const int size = ikcp_peeksize(kcp);
		if (size < 0) {
			return;
		}
		if (static_cast<std::size_t>(size) > options.maxMessageSize) {
			Close(boost::system::errc::make_error_code(boost::system::errc::message_size));
			return;
		}
		if (!established) {
			std::vector<std::uint8_t> message(static_cast<std::size_t>(size));
			const int				  received = ikcp_recv(kcp, reinterpret_cast<char*>(message.data()), size);
			if (received < 0) {
				return;
			}
			message.resize(static_cast<std::size_t>(received));
			HandleHandshakeMessage(message);
			continue;
		}
		if (receiveOperations.empty()) {
			return;
		}
		auto& operation = receiveOperations.front();
		if (static_cast<std::size_t>(size) > operation.buffer.size()) {
			auto handler = std::move(operation.handler);
			receiveOperations.pop_front();
			if (handler) {
				handler(boost::system::errc::make_error_code(boost::system::errc::message_size), 0);
			}
			continue;
		}
		auto*	  destination = static_cast<char*>(operation.buffer.data());
		const int received	  = ikcp_recv(kcp, destination, size);
		if (received < 0) {
			return;
		}
		auto handler = std::move(operation.handler);
		receiveOperations.pop_front();
		if (handler) {
			handler({}, static_cast<std::size_t>(received));
		}
	}
}

void KcpSocketState::Input(const char* data, std::size_t size) {
	if (!open.load() || !kcp || size > static_cast<std::size_t>(std::numeric_limits<long>::max())) {
		return;
	}
	if (ikcp_input(kcp, data, static_cast<long>(size)) == 0) {
		Update();
	}
}

void KcpSocketState::HandleKcpOutput(const char* data, std::size_t size) {
	if (!open.load() || !kcp || !output) {
		return;
	}
	for (auto it = sentSegments.begin(); it != sentSegments.end();) {
		if (static_cast<std::int32_t>(it->first - kcp->snd_una) < 0) {
			it = sentSegments.erase(it);
		} else {
			++it;
		}
	}

	// KCP output consists of 24-byte segment headers. Track first transmissions
	// by sequence number so each async_send completes after all of its fragments'
	// local UDP sends finish; repeated sequence numbers are retransmissions.
	auto read_u32 = [](const char* bytes) {
		return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[0])) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[1])) << 8U) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[2])) << 16U) |
			(static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[3])) << 24U);
	};
	constexpr std::size_t						   k_segment_header_size = 24;
	constexpr std::uint8_t						   k_push_command		 = 81;
	std::vector<std::shared_ptr<KcpSendOperation>> operations;
	std::size_t									   offset = 0;
	while (size - offset >= k_segment_header_size) {
		const auto* segment		 = data + offset;
		const auto	segment_size = static_cast<std::size_t>(read_u32(segment + 20));
		if (segment_size > size - offset - k_segment_header_size) {
			break;
		}
		if (static_cast<std::uint8_t>(segment[4]) == k_push_command) {
			const auto						  sequence = read_u32(segment + 12);
			auto							  sent	   = sentSegments.find(sequence);
			std::shared_ptr<KcpSendOperation> operation;
			if (sent != sentSegments.end()) {
				operation = sent->second.lock();
			} else {
				auto pending = std::find_if(sendOperations.begin(), sendOperations.end(),
					[](const auto& candidate) { return !candidate->completed && candidate->segments_remaining != 0; });
				if (pending != sendOperations.end()) {
					operation = *pending;
					--operation->segments_remaining;
					sentSegments.emplace(sequence, operation);
				}
			}
			if (operation && !operation->completed &&
				std::find(operations.begin(), operations.end(), operation) == operations.end()) {
				operations.push_back(std::move(operation));
			}
		}
		offset += k_segment_header_size + segment_size;
	}

	for (const auto& operation : operations) {
		++operation->pending_datagrams;
	}
	std::weak_ptr<KcpSocketState> weak = shared_from_this();
	output(data, size, [weak, operations = std::move(operations)](const boost::system::error_code& error) {
		if (auto state = weak.lock()) {
			state->CompleteOutput(operations, error);
		}
	});
}

void KcpSocketState::CompleteOutput(
	const std::vector<std::shared_ptr<KcpSendOperation>>& operations,
	const boost::system::error_code&					  error) {
	if (!open.load()) {
		return;
	}
	if (error) {
		for (const auto& operation : operations) {
			CompleteSend(operation, error);
		}
		Close(error);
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

void KcpSocketState::CompleteSend(const std::shared_ptr<KcpSendOperation>& operation,
	const boost::system::error_code&									   error) {
	if (operation->completed) {
		return;
	}
	operation->completed = true;
	auto pending		 = std::find(sendOperations.begin(), sendOperations.end(), operation);
	if (pending != sendOperations.end()) {
		sendOperations.erase(pending);
	}
	auto handler = std::move(operation->handler);
	if (handler) {
		handler(error, error ? 0 : operation->bytes);
	}
}

void KcpSocketState::Close(const boost::system::error_code& reason) {
	if (!open.exchange(false)) {
		return;
	}
	closeReason = reason ? reason : boost::asio::error::operation_aborted;
	boost::system::error_code ignored;
	timer.cancel(ignored);
	if (socket) {
		socket->cancel(ignored);
		socket->close(ignored);
	}
	if (kcp) {
		ikcp_release(kcp);
		kcp = nullptr;
	}
	NotifyPendingReceives(shared_from_this(), closeReason);
	ConnectHandler pending_connect;
	pending_connect.swap(connectHandler);
	if (pending_connect) {
		pending_connect(closeReason);
	}
	auto pending_sends = std::move(sendOperations);
	sendOperations.clear();
	sentSegments.clear();
	for (auto& operation : pending_sends) {
		if (!operation->completed) {
			operation->completed = true;
			auto handler		 = std::move(operation->handler);
			if (handler) {
				handler(closeReason, 0);
			}
		}
	}
	std::function<void()> on_closed_callback;
	on_closed_callback.swap(onClosed);
	if (on_closed_callback) {
		on_closed_callback();
	}
}
} // namespace net::detail
