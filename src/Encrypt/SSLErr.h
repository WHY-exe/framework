#pragma once

#include <openssl/err.h>
#include <boost/system/error_code.hpp>

#include <string>

namespace sslerr {

enum class Errc : char {
	operation_failed = 1,
	buffer_too_small,
	invalid_context,
	invalid_argument,
};

class OpensslErrorCategory final : public boost::system::error_category {
public:
	const char* name() const noexcept override {
		return "openssl";
	}

	std::string message(int value) const override {
		if (value == 0) {
			return "no OpenSSL error";
		}

		std::string error(256, 0);
		ERR_error_string_n(static_cast<unsigned long>(value),
			&error[0],
			error.length());
		error.resize(error.find_first_of('\0'));

		return error;
	}
};

class SslErrorCategory final : public boost::system::error_category {
public:
	const char* name() const noexcept override {
		return "ssl";
	}

	std::string message(int value) const override {
		switch (static_cast<Errc>(value)) {
			case Errc::operation_failed:
				return "SSL operation failed";
			case Errc::buffer_too_small:
				return "SSL output buffer too small";
			case Errc::invalid_context:
				return "SSL evp context invalid";
			case Errc::invalid_argument:
				return "invalid argument";
			default:
				return "unknown SSL error";
		}
	}
};

inline const boost::system::error_category& openssl_category() {
	static OpensslErrorCategory category;
	return category;
}

inline const boost::system::error_category& ssl_category() {
	static SslErrorCategory category;
	return category;
}

inline boost::system::error_code MakeEc(unsigned long openssl_error) {
	return {
		static_cast<int>(openssl_error),
		openssl_category()
	};
}

inline boost::system::error_code MakeEc(Errc error) {
	return {
		static_cast<int>(error),
		ssl_category()
	};
}

inline boost::system::error_code LastError() {
	return MakeEc(ERR_get_error());
}

inline boost::system::error_code ConsumeError() {
	unsigned long err = ERR_get_error();

	if (err != 0) {
		return MakeEc(err);
	}

	return MakeEc(Errc::operation_failed);
}

} // namespace sslerr

namespace boost {
namespace system {

template <>
struct is_error_code_enum<sslerr::Errc> {
	static const bool value = true;
};

} // namespace system
} // namespace boost
