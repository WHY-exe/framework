#pragma once

#define DEL_COPY_CTOR(class_name)                      \
	class_name(const class_name&)			 = delete; \
	class_name& operator=(const class_name&) = delete;

#define DEFAULT_COPY_CTOR(class_name)                   \
	class_name(const class_name&)			 = default; \
	class_name& operator=(const class_name&) = default;

#define DEL_MOVE_CTOR(class_name)                 \
	class_name(class_name&&)			= delete; \
	class_name& operator=(class_name&&) = delete;

#define DEFAULT_MOVE_CTOR(class_name)                       \
	class_name(class_name&&) noexcept			 = default; \
	class_name& operator=(class_name&&) noexcept = default;

#include <string_view>

namespace util {
namespace detail {

constexpr std::string_view ExtractClassAndMethod(std::string_view pretty_func) {
	const auto func_start = pretty_func.find('(');
	if (func_start == std::string_view::npos) {
		return "";
	}

	auto end_pos = func_start;
	while (end_pos > 0 && pretty_func[end_pos - 1] != ' ') {
		--end_pos;
	}

	return pretty_func.substr(end_pos, func_start - end_pos);
}

} //namespace detail
} //namespace util

#ifdef _MSC_VER
#	define FUNC_NAME __FUNCTION__
#else
#	define FUNC_NAME ::util::detail::ExtractClassAndMethod(__PRETTY_FUNCTION__).data()
#endif
