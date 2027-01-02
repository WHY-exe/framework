#include "InvokeHandler.h"
#include "KcpState.h"

#include <boost/asio/bind_executor.hpp>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace net::detail {
namespace {
using Clock								 = std::chrono::steady_clock;
constexpr std::size_t k_max_message_size = 255U * (1400U - 24U);

IUINT32 CurrentMilliseconds() {
	static const auto start	  = Clock::now();
	const auto		  elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
	return static_cast<IUINT32>(elapsed);
}

} // namespace

bool ValidKcpOptions(const KcpOptions& options) {
	const bool tls_disabled = options.tlsPsk.empty() && options.tlsPskIdentity.empty();
	const bool tls_enabled	= options.tlsPsk.size() == 32 &&
		!options.tlsPskIdentity.empty() && options.tlsPskIdentity.size() <= 128;
	return options.maxSessions != 0 && options.maxMessageSize != 0 &&
		options.maxMessageSize <= k_max_message_size && options.updateIntervalMs >= 10 &&
		options.updateIntervalMs <= 5000 && options.sendWindow > 0 && options.receiveWindow > 0 &&
		options.handshakeTimeoutMs >= 100 && options.handshakeTimeoutMs <= 60000 &&
		(tls_disabled || tls_enabled) &&
		((options.fecDataShards == 0 && options.fecParityShards == 0) ||
			(options.fecDataShards > 0 && options.fecParityShards > 0 &&
				options.fecDataShards <= 255 && options.fecParityShards <= 255 &&
				options.fecDataShards + options.fecParityShards <= 256));
}

bool ConfigureKcp(const std::shared_ptr<KcpSocketState>& state) {
	state->kcp = ikcp_create(state->conversation, state.get());
	if (!state->kcp) {
		return false;
	}
	if (!state->fec.IsValid()) {
		ikcp_release(state->kcp);
		state->kcp = nullptr;
		return false;
	}
	ikcp_setoutput(state->kcp, [](const char* data, int size, ikcpcb*, void* user) {
		auto* socket = static_cast<KcpSocketState*>(user);
		socket->HandleKcpOutput(data, static_cast<std::size_t>(size));
		return 0;
	});
	ikcp_nodelay(state->kcp, state->options.nodelay, state->options.updateIntervalMs,
		state->options.fastResend, state->options.disableCongestionControl);
	ikcp_wndsize(state->kcp, state->options.sendWindow, state->options.receiveWindow);
	if (!state->options.tlsPsk.empty()) {
		state->tls		= std::make_unique<KcpTlsHandler>();
		const auto weak = state->weak_from_this();
		if (!state->tls->Initialize(
				state->clientSide, state->options.tlsPskIdentity,
				state->options.tlsPsk, state->options.maxMessageSize,
				[weak](const std::vector<KcpTlsHandler::Packet>& packets, std::size_t* segmentCount) {
					auto socket = weak.lock();
					return socket && socket->open.load() && socket->kcp &&
						socket->QueueTlsPackets(packets, segmentCount);
				},
				[weak] {
					if (auto socket = weak.lock()) {
						socket->FinishEstablish();
					}
				})) {
			ikcp_release(state->kcp);
			state->kcp = nullptr;
			state->tls.reset();
			return false;
		}
	}
	return true;
}

KcpSocketState::KcpSocketState(KcpExecutor executor_, std::uint32_t conversation_,
	KcpOptions options_, bool clientSide_)
	: executor(std::move(executor_))
	, timer(executor)
	, handshakeTimer(executor)
	, conversation(conversation_)
	, options(std::move(options_))
	, fec(options.fecDataShards, options.fecParityShards)
	, clientSide(clientSide_)
	, handshake(
		  clientSide_,
		  [this](const std::vector<std::uint8_t>& message) {
			  if (!open.load() || !kcp) {
				  return;
			  }
			  if (ikcp_send(kcp, reinterpret_cast<const char*>(message.data()), static_cast<int>(message.size())) < 0) {
				  Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
			  } else {
				  const auto mss	  = static_cast<std::size_t>(kcp->mss);
				  const auto segments = std::max<std::size_t>(
					  1, (message.size() + mss - 1) / mss);
				  sendQueue.IgnoreNextSegments(segments);
			  }
		  },
		  [this] { StartHandshakeTimeout(); },
		  [this](const boost::system::error_code& error) { Close(error); },
		  [this] { Establish(); }) {}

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
		InvokeHandler(handler, closeReason ? closeReason : boost::asio::error::not_connected);
		return;
	}
	if (!clientSide) {
		InvokeHandler(handler, boost::asio::error::not_connected);
		return;
	}
	if (established) {
		InvokeHandler(handler, boost::asio::error::already_connected);
		return;
	}
	if (handshake.started()) {
		InvokeHandler(handler, boost::system::errc::make_error_code(boost::system::errc::operation_in_progress));
		return;
	}
	if (handler) {
		connectHandler = std::move(handler);
	}
	handshake.Begin(conversation);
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

void KcpSocketState::Establish() {
	KcpExecutionScope scope(this);
	if (kcpHandshakeComplete || !open.load()) {
		return;
	}
	kcpHandshakeComplete = true;
	if (tls) {
		if (!tls->StartHandshake()) {
			Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
		}
		return;
	}
	FinishEstablish();
}

void KcpSocketState::FinishEstablish() {
	if (established || !open.load()) {
		return;
	}
	established = true;
	boost::system::error_code ignored;
	handshakeTimer.cancel(ignored);
	if (clientSide) {
		auto handler = std::move(connectHandler);
		InvokeHandler(handler, boost::system::error_code{});
	} else if (onEstablished) {
		auto callback = std::move(onEstablished);
		callback(shared_from_this());
	}
}

bool KcpSocketState::QueueTlsPackets(
	const std::vector<KcpTlsHandler::Packet>& packets, std::size_t* segmentCount) {
	std::size_t segments = 0;
	const auto	mss		 = static_cast<std::size_t>(kcp->mss);
	if (mss == 0) {
		return false;
	}
	for (const auto& packet : packets) {
		if (packet.empty() || packet.size() > k_max_message_size ||
			packet.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
			ikcp_send(kcp, reinterpret_cast<const char*>(packet.data()),
				static_cast<int>(packet.size())) < 0) {
			return false;
		}
		segments += std::max<std::size_t>(1, (packet.size() + mss - 1) / mss);
	}
	if (segmentCount) {
		*segmentCount = segments;
	} else {
		sendQueue.IgnoreNextSegments(segments);
	}
	return true;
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
	KcpExecutionScope scope(this);
	if (tls && established) {
		tls->DeliverMessages(receiveQueue);
	}
	while (open.load() && kcp) {
		if (tls && established && receiveQueue.empty() && tls->HasPendingMessages()) {
			return;
		}
		const int size = ikcp_peeksize(kcp);
		if (size < 0) {
			return;
		}
		if ((!tls && static_cast<std::size_t>(size) > options.maxMessageSize) ||
			(tls && static_cast<std::size_t>(size) > k_max_message_size)) {
			Close(boost::system::errc::make_error_code(boost::system::errc::message_size));
			return;
		}
		if (!kcpHandshakeComplete) {
			std::vector<std::uint8_t> message(static_cast<std::size_t>(size));
			const int				  received = ikcp_recv(kcp, reinterpret_cast<char*>(message.data()), size);
			if (received < 0) {
				return;
			}
			message.resize(static_cast<std::size_t>(received));
			handshake.Handle(message);
			continue;
		}
		if (tls) {
			std::vector<std::uint8_t> message(static_cast<std::size_t>(size));
			const int				  received = ikcp_recv(kcp,
								reinterpret_cast<char*>(message.data()), size);
			if (received < 0) {
				return;
			}
			message.resize(static_cast<std::size_t>(received));
			if (!tls->ReceiveMessage(message.data(), message.size())) {
				Close(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
				return;
			}
			continue;
		}
		if (receiveQueue.empty()) {
			return;
		}
		const auto& operation = receiveQueue.front();
		if (static_cast<std::size_t>(size) > operation.buffer.size()) {
			receiveQueue.CompleteFront(
				boost::system::errc::make_error_code(boost::system::errc::message_size), 0);
			continue;
		}
		auto*	  destination = static_cast<char*>(operation.buffer.data());
		const int received	  = ikcp_recv(kcp, destination, size);
		if (received < 0) {
			return;
		}
		receiveQueue.CompleteFront({}, static_cast<std::size_t>(received));
	}
}

bool KcpSocketState::Input(const char* data, std::size_t size) {
	if (!open.load() || !kcp) {
		return false;
	}
	if (fec.IsFecPacket(data, size)) {
		const auto result = fec.Decode(data, size, CurrentMilliseconds(),
			[this](const std::uint8_t* packet, std::size_t packetSize) {
				InputKcp(reinterpret_cast<const char*>(packet), packetSize);
				return 0;
			});
		if (result < 0) {
			Close(boost::system::errc::make_error_code(boost::system::errc::io_error));
		}
		return result == 0;
	}
	return InputKcp(data, size);
}

bool KcpSocketState::InputKcp(const char* data, std::size_t size) {
	if (size > static_cast<std::size_t>(std::numeric_limits<long>::max())) {
		return false;
	}
	const bool accepted = ikcp_input(kcp, data, static_cast<long>(size)) == 0;
	if (accepted) {
		Update();
	}
	return accepted;
}

void KcpSocketState::HandleKcpOutput(const char* data, std::size_t size) {
	if (!open.load() || !kcp || !output) {
		return;
	}
	auto operations = sendQueue.TrackOutput(data, size, kcp->snd_una);

	auto	   weak				  = weak_from_this();
	auto	   pending_operations = std::make_shared<std::vector<std::shared_ptr<KcpSendOperation>>>(std::move(operations));
	const auto result			  = fec.Encode(data, size,
					[weak, pending_operations](const std::uint8_t* packet, std::size_t packetSize) {
			auto state = weak.lock();
			if (!state || !state->open.load() || !state->output) {
				return -1;
			}
			for (const auto& operation : *pending_operations) {
				++operation->pending_datagrams;
			}
			state->output(reinterpret_cast<const char*>(packet), packetSize,
							[weak, pending_operations](const boost::system::error_code& error) {
					if (auto output_state = weak.lock()) {
						KcpExecutionScope scope(output_state.get());
						output_state->sendQueue.CompleteOutput(*pending_operations, error);
					}
				});
			return 0;
		});
	if (result != 0) {
		const auto error = boost::system::errc::make_error_code(boost::system::errc::io_error);
		sendQueue.CompleteOutput(*pending_operations, error);
		Close(error);
	}
}

void KcpSocketState::Close(const boost::system::error_code& reason) {
	if (!open.exchange(false)) {
		return;
	}
	closeReason = reason ? reason : boost::asio::error::operation_aborted;
	boost::system::error_code ignored;
	timer.cancel(ignored);
	handshakeTimer.cancel(ignored);
	if (socket) {
		socket->cancel(ignored);
		socket->close(ignored);
	}
	if (kcp) {
		ikcp_release(kcp);
		kcp = nullptr;
	}
	receiveQueue.FailAll(closeReason);
	ConnectHandler pending_connect;
	pending_connect.swap(connectHandler);
	if (pending_connect) {
		pending_connect(closeReason);
	}
	sendQueue.FailAll(closeReason);
	std::function<void()> on_closed_callback;
	on_closed_callback.swap(onClosed);
	if (on_closed_callback) {
		on_closed_callback();
	}
}
} // namespace net::detail
