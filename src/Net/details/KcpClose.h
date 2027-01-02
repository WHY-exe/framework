#pragma once

#include "KcpState.h"

#include <exception>
#include <future>
#include <memory>
#include <utility>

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
	auto completion = std::make_shared<std::promise<void>>();
	auto completed	= completion->get_future();
	state->executor.post([state = std::move(state), completion] {
		try {
			KcpExecutionScope scope(state.get());
			state->Close();
			state->executor.post([completion] {
				completion->set_value();
			},
				std::allocator<void>{});
		} catch (...) {
			completion->set_exception(std::current_exception());
		}
	},
		std::allocator<void>{});
	completed.get();
}

} // namespace net::detail
