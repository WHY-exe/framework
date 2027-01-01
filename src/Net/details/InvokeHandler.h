#pragma once

#include <functional>
#include <utility>

namespace net::detail {

template <typename Handler, typename... Args>
void InvokeHandler(Handler& handler, Args&&... args) {
	if (handler) {
		std::invoke(handler, std::forward<Args>(args)...);
	}
}

} // namespace net::detail
