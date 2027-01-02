#include "DohResolver.h"

#include "details/DohDnsMessage.h"
#include "details/DohResolverState.h"
#include "../details/InvokeHandler.h"

#include <boost/asio/ssl/context.hpp>

#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace net {
namespace detail {
namespace {

bool ParseService(const std::string& service, unsigned short& port) {
	if (service.empty()) {
		return false;
	}
	unsigned int value = 0;
	for (const auto ch : service) {
		if (ch < '0' || ch > '9') {
			return false;
		}
		const auto digit = static_cast<unsigned int>(ch - '0');
		if (value > (std::numeric_limits<unsigned short>::max() - digit) / 10) {
			return false;
		}
		value = value * 10 + digit;
	}
	if (value == 0) {
		return false;
	}
	port = static_cast<unsigned short>(value);
	return true;
}

bool ValidOptions(const DohOptions& options) {
	unsigned short port = 0;
	if (options.server.empty() || !ParseService(options.port, port) ||
		options.target.empty() || options.target.front() != '/' ||
		options.timeout.count() <= 0 || options.maxResponseSize < 12 ||
		options.maxResponseSize > 65535) {
		return false;
	}
	if (!options.connectAddress.empty()) {
		boost::system::error_code error;
		boost::asio::ip::make_address(options.connectAddress, error);
		if (error) {
			return false;
		}
	}
	for (const auto ch : options.server) {
		const auto value = static_cast<unsigned char>(ch);
		if (!((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
				(value >= '0' && value <= '9') || value == '.' || value == '-')) {
			return false;
		}
	}
	for (const auto ch : options.target) {
		const auto value = static_cast<unsigned char>(ch);
		if (value <= 0x20 || value >= 0x7f || value == '#') {
			return false;
		}
	}
	return true;
}

} // namespace
} // namespace detail

DohResolver::DohResolver(std::shared_ptr<detail::DohResolverState> state)
	: state_(std::move(state)) {}

DohResolver::~DohResolver() {
	try {
		close();
	} catch (...) {
	}
}

DohResolver& DohResolver::operator=(DohResolver&& other) noexcept {
	if (this != &other) {
		try {
			close();
		} catch (...) {
		}
		state_ = std::move(other.state_);
	}
	return *this;
}

void DohResolver::cancel() const {
	if (state_) {
		state_->CancelOperations(false);
	}
}

void DohResolver::close() const {
	if (state_) {
		state_->CancelOperations(true);
	}
}

bool DohResolver::is_open() const noexcept {
	return state_ && state_->IsOpen();
}

Result<DohResolver> DohResolver::Make(boost::asio::io_context& context, DohOptions options) {
	return Make(Executor(context.get_executor()), std::move(options));
}

Result<DohResolver> DohResolver::Make(const Executor& executor, DohOptions options) {
	if (!detail::ValidOptions(options)) {
		return MAKE_EC_V(boost::system::errc::make_error_code(boost::system::errc::invalid_argument),
			"invalid DoH options");
	}
	try {
		unsigned short server_port = 0;
		if (!detail::ParseService(options.port, server_port)) {
			return MAKE_EC_V(boost::system::errc::make_error_code(boost::system::errc::invalid_argument),
				"invalid DoH port");
		}
		auto ssl_context = std::make_shared<boost::asio::ssl::context>(
			boost::asio::ssl::context::tls_client);
		if (options.caFile.empty()) {
			ssl_context->set_default_verify_paths();
		} else {
			ssl_context->load_verify_file(options.caFile);
		}
		ssl_context->set_verify_mode(boost::asio::ssl::verify_peer);
		auto state = std::make_shared<detail::DohResolverState>(
			executor, std::move(options), std::move(ssl_context), server_port);
		return DohResolver(std::move(state));
	} catch (const boost::system::system_error& error) {
		return MAKE_EC_V(error.code(), "initializing DoH TLS");
	} catch (const std::exception& error) {
		return MAKE_EXCEPT("std::exception", error.what());
	}
}

void DohResolver::async_resolve(const std::string& host, const std::string& service,
	ResolveHandler handler) const {
	if (!state_ || !state_->IsOpen()) {
		detail::InvokeHandler(handler, boost::asio::error::operation_aborted, Results{});
		return;
	}
	unsigned short port = 0;
	if (host.empty() || !detail::ParseService(service, port)) {
		detail::InvokeHandler(handler, boost::asio::error::invalid_argument, Results{});
		return;
	}
	try {
		std::vector<unsigned char> validation_query;
		if (!detail::BuildDnsQuery(host, 1, 0, validation_query)) {
			detail::InvokeHandler(handler, boost::asio::error::invalid_argument, Results{});
			return;
		}
		detail::StartDohOperation(state_, host, port, std::move(handler));
	} catch (const std::bad_alloc&) {
		detail::InvokeHandler(handler,
			boost::system::errc::make_error_code(boost::system::errc::not_enough_memory), Results{});
	} catch (const std::exception&) {
		detail::InvokeHandler(handler, boost::asio::error::fault, Results{});
	}
}

} // namespace net
