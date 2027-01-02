#include "KcpSocket.h"
#include "../details/InvokeHandler.h"
#include "details/KcpClose.h"
#include "details/KcpState.h"

#include <algorithm>
#include <boost/asio/bind_executor.hpp>
#include <boost/asio/dispatch.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/strand.hpp>
#include <new>
#include <utility>
#include <vector>

namespace net {
namespace {
boost::system::error_code KcpError() {
	return boost::system::errc::make_error_code(boost::system::errc::protocol_error);
}
} // namespace

KcpSocket::KcpSocket(std::shared_ptr<detail::KcpSocketState> state)
	: state_(std::move(state)) {}

KcpSocket::~KcpSocket() {
	close();
}

KcpSocket::KcpSocket(KcpSocket&& other) noexcept
	: state_(std::move(other.state_)) {}

KcpSocket& KcpSocket::operator=(KcpSocket&& other) noexcept {
	if (this != &other) {
		close();
		state_ = std::move(other.state_);
	}
	return *this;
}

Result<KcpSocket> KcpSocket::Make(boost::asio::io_context& context, std::uint32_t conversation, KcpOptions options) {
	return Make(Executor(context.get_executor()), conversation, std::move(options));
}

Result<KcpSocket> KcpSocket::Make(const Executor& executor,
	std::uint32_t conversation, KcpOptions options) {
	if (!detail::ValidKcpOptions(options)) {
		return MAKE_EC_V(boost::system::errc::make_error_code(boost::system::errc::invalid_argument),
			"invalid KCP options");
	}
	try {
		auto strand = boost::asio::make_strand(executor);
		auto state	= std::make_shared<detail::KcpSocketState>(
			 std::move(strand), conversation, std::move(options), true);
		return KcpSocket(std::move(state));
	} catch (const boost::system::system_error& error) {
		return MAKE_EC_V(error.code(), "creating KCP client state");
	} catch (const std::exception& error) {
		return MAKE_EXCEPT("std::exception", error.what());
	}
}

void KcpSocket::async_connect(const Udp::endpoint& remote, ConnHandler handler) {
	if (!state_) {
		detail::InvokeHandler(handler, boost::asio::error::operation_aborted);
		return;
	}
	auto state = state_;
	boost::asio::post(state->executor, [state, remote, handler = std::move(handler)]() mutable {
		if (!state->open.load()) {
			detail::InvokeHandler(handler,
				state->closeReason ? state->closeReason : boost::asio::error::operation_aborted);
			return;
		}
		if (!state->clientSide) {
			detail::InvokeHandler(handler, boost::asio::error::not_connected);
			return;
		}
		if (state->transportConnecting || state->transportReady || state->handshake.started() || state->established) {
			detail::InvokeHandler(handler, state->established ? boost::asio::error::already_connected : boost::system::errc::make_error_code(boost::system::errc::operation_in_progress));
			return;
		}
		state->transportConnecting = true;
		state->remote			   = remote;
		state->connectHandler	   = std::move(handler);
		try {
			state->socket = std::make_unique<Udp::socket>(state->executor);
			state->socket->open(remote.protocol());
			state->socket->async_connect(remote,
				boost::asio::bind_executor(state->executor, [state](const boost::system::error_code& error) {
					if (!state->open.load()) {
						return;
					}
					state->transportConnecting = false;
					if (error) {
						state->Close(error);
						return;
					}
					try {
						if (!detail::ConfigureKcp(state)) {
							state->Close(boost::system::errc::make_error_code(
								boost::system::errc::not_enough_memory));
							return;
						}
						auto weak	  = state->weak_from_this();
						state->output = [weak](const char* data, std::size_t size,
											detail::KcpSocketState::OutputCompletion completion) {
							auto socket = weak.lock();
							if (socket && socket->open.load() && socket->socket) {
								auto bytes = std::make_shared<std::vector<char>>(data, data + size);
								socket->socket->async_send(boost::asio::buffer(*bytes),
									boost::asio::bind_executor(socket->executor,
										[bytes, completion = std::move(completion)](
											const boost::system::error_code& send_error, std::size_t) {
											completion(send_error);
										}));
							} else {
								completion(boost::asio::error::operation_aborted);
							}
						};
						state->transportReady = true;
						state->StartClientReceive();
						state->StartUpdate();
						state->BeginConnect({});
					} catch (const boost::system::system_error& setup_error) {
						state->Close(setup_error.code());
					} catch (const std::bad_alloc&) {
						state->Close(boost::system::errc::make_error_code(boost::system::errc::not_enough_memory));
					} catch (const std::exception&) {
						state->Close(boost::system::errc::make_error_code(boost::system::errc::io_error));
					}
				}));
		} catch (const boost::system::system_error& error) {
			state->transportConnecting = false;
			state->Close(error.code());
		} catch (const std::bad_alloc&) {
			state->transportConnecting = false;
			state->Close(boost::system::errc::make_error_code(boost::system::errc::not_enough_memory));
		} catch (const std::exception&) {
			state->transportConnecting = false;
			state->Close(boost::system::errc::make_error_code(boost::system::errc::io_error));
		}
	});
}

void KcpSocket::async_send(boost::asio::const_buffer buffer, SendHandler handler) {
	if (!state_) {
		detail::InvokeHandler(handler, boost::asio::error::operation_aborted, 0);
		return;
	}
	auto state = state_;
	boost::asio::post(state->executor,
		[state, buffer, handler = std::move(handler)]() mutable {
			if (!state->open.load()) {
				detail::InvokeHandler(handler,
					state->closeReason ? state->closeReason : boost::asio::error::operation_aborted, 0);
				return;
			}
			if (!state->established || !state->kcp) {
				detail::InvokeHandler(handler, boost::asio::error::not_connected, 0);
				return;
			}
			if (buffer.size() > state->options.maxMessageSize) {
				detail::InvokeHandler(handler,
					boost::system::errc::make_error_code(boost::system::errc::message_size), 0);
				return;
			}
			if (state->tls) {
				try {
					std::size_t segments = 0;
					if (!state->tls->WriteMessage(
							static_cast<const std::uint8_t*>(buffer.data()), buffer.size(), segments)) {
						const auto error = KcpError();
						detail::InvokeHandler(handler, error, 0);
						state->Close(error);
						return;
					}
					state->sendQueue.Enqueue(std::move(handler), buffer.size(), segments);
					state->Update();
				} catch (const std::bad_alloc&) {
					detail::InvokeHandler(handler,
						boost::system::errc::make_error_code(boost::system::errc::not_enough_memory), 0);
				}
				return;
			}
			const int result = ikcp_send(state->kcp,
				static_cast<const char*>(buffer.data()), static_cast<int>(buffer.size()));
			if (result < 0) {
				detail::InvokeHandler(handler, KcpError(), 0);
				return;
			}
			const auto mss		= static_cast<std::size_t>(state->kcp->mss);
			const auto segments = std::max<std::size_t>(1, (buffer.size() + mss - 1) / mss);
			state->sendQueue.Enqueue(std::move(handler), buffer.size(), segments);
			state->Update();
		});
}

void KcpSocket::async_receive(boost::asio::mutable_buffer buffer, ReceiveHandler handler) {
	if (!state_) {
		detail::InvokeHandler(handler, boost::asio::error::operation_aborted, 0);
		return;
	}
	auto state = state_;
	boost::asio::post(state->executor, [state, buffer, handler = std::move(handler)]() mutable {
		if (!handler) {
			return;
		}
		if (!state->open.load()) {
			detail::InvokeHandler(handler,
				state->closeReason ? state->closeReason : boost::asio::error::operation_aborted, 0);
			return;
		}
		if (!state->established || !state->kcp) {
			detail::InvokeHandler(handler, boost::asio::error::not_connected, 0);
			return;
		}
		state->receiveQueue.Enqueue(buffer, std::move(handler));
		state->DrainMessages();
	});
}

void KcpSocket::close() {
	if (!state_) {
		return;
	}
	auto state = std::move(state_);
	detail::CloseSynchronously(std::move(state));
}

bool KcpSocket::is_open() const noexcept {
	return state_ && state_->open.load();
}

const KcpSocket::Udp::endpoint& KcpSocket::remote_endpoint() const noexcept {
	static const Udp::endpoint empty;
	return state_ ? state_->remote : empty;
}
} // namespace net
