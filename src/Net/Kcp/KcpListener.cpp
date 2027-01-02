#include "KcpListener.h"
#include "../details/InvokeHandler.h"
#include "details/KcpClose.h"
#include "details/KcpState.h"

#include <boost/asio/dispatch.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/strand.hpp>

#include <utility>

namespace net {
KcpListener::KcpListener(std::shared_ptr<detail::KcpListenerState> state)
	: state_(std::move(state)) {}

KcpListener::~KcpListener() {
	close();
}

KcpListener::KcpListener(KcpListener&& other) noexcept
	: state_(std::move(other.state_)) {}

KcpListener& KcpListener::operator=(KcpListener&& other) noexcept {
	if (this != &other) {
		close();
		state_ = std::move(other.state_);
	}
	return *this;
}

Result<KcpListener> KcpListener::Listen(boost::asio::io_context& context,
	const Udp::endpoint& local, KcpOptions options) {
	return Listen(Executor(context.get_executor()), local, std::move(options));
}

Result<KcpListener> KcpListener::Listen(const Executor& executor,
	const Udp::endpoint& local, KcpOptions options) {
	if (!detail::ValidKcpOptions(options)) {
		return MAKE_EC_V(boost::system::errc::make_error_code(boost::system::errc::invalid_argument),
			"invalid KCP options");
	}
	try {
		auto strand = boost::asio::make_strand(executor);
		auto state	= std::make_shared<detail::KcpListenerState>(
			 std::move(strand), local, std::move(options));
		state->StartReceive();
		return KcpListener(std::move(state));
	} catch (const boost::system::system_error& error) {
		return MAKE_EC_V(error.code(), "opening KCP listener UDP socket");
	} catch (const std::exception& error) {
		return MAKE_EXCEPT("std::exception", error.what());
	}
}

void KcpListener::async_accept(AcceptHandler handler) {
	if (!state_) {
		detail::InvokeHandler(handler, boost::asio::error::operation_aborted, KcpSocket{});
		return;
	}
	auto state = state_;
	boost::asio::post(state->executor, [state, handler = std::move(handler)]() mutable {
		if (!handler) {
			return;
		}
		if (!state->open.load()) {
			detail::InvokeHandler(handler,
				state->closeReason ? state->closeReason : boost::asio::error::operation_aborted, KcpSocket{});
		} else if (!state->accepted.empty()) {
			auto peer = std::move(state->accepted.front());
			state->accepted.pop_front();
			detail::InvokeHandler(handler, boost::system::error_code{}, std::move(peer));
		} else {
			state->acceptHandlers.push_back(std::move(handler));
		}
	});
}

void KcpListener::close() {
	if (!state_) {
		return;
	}
	auto state = std::move(state_);
	detail::CloseSynchronously(std::move(state));
}

bool KcpListener::is_open() const noexcept {
	return state_ && state_->open.load();
}

KcpListener::Udp::endpoint KcpListener::local_endpoint() const {
	return state_ ? state_->local : Udp::endpoint{};
}
} // namespace net
