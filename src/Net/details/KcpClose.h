#pragma once

#include "KcpState.h"

#include <boost/asio/io_context.hpp>

#include <atomic>
#include <chrono>
#include <exception>
#include <future>
#include <memory>

namespace net::detail {

template <typename State>
void CloseSynchronously(std::shared_ptr<State> state) {
	if (!state || !state->open.load()) {
		return;
	}
	if (KcpExecutionScope::IsCurrent(state.get())) {
		state->Close();
		return;
	}

	auto completion				 = std::make_shared<std::promise<void>>();
	auto completed				 = completion->get_future();
	auto close_started			 = std::make_shared<std::atomic_bool>(false);
	auto close_on_current_thread = [state, completion, close_started] {
		if (close_started->exchange(true)) {
			return;
		}
		try {
			{
				KcpExecutionScope scope(state.get());
				state->Close();
			}
			completion->set_value();
		} catch (...) {
			completion->set_exception(std::current_exception());
		}
	};
	state->executor.post(close_on_current_thread, std::allocator<void>{});

	auto inner_executor = state->executor.get_inner_executor();
	if (auto* io_executor = inner_executor.template target<boost::asio::io_context::executor_type>()) {
		// io_context has no dedicated worker, so help it dispatch the close task.
		auto&			   context = io_executor->context();
		std::exception_ptr dispatch_exception;
		while (completed.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
			try {
				if (context.run_one() == 0) {
					// A stopped context cannot run the posted task. Claim it and close
					// inline; the queued copy becomes a no-op.
					close_on_current_thread();
					completed.wait();
				}
			} catch (...) {
				if (!dispatch_exception) {
					dispatch_exception = std::current_exception();
				}
			}
		}
		completed.get();
		if (dispatch_exception) {
			std::rethrow_exception(dispatch_exception);
		}
	} else {
		// Other executor types must service their own posted work.
		completed.get();
	}
}

} // namespace net::detail
