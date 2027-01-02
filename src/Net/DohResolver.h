#pragma once

#include "Misc/Error.h"

#include <boost/asio/async_result.hpp>
#include <boost/asio/executor.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/system/error_code.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace net {
namespace detail {
struct DohResolverState;
}

struct DohOptions {
	// HTTPS origin settings. Defaults to Cloudflare's RFC 8484 endpoint.
	std::string server = "cloudflare-dns.com";
	std::string port   = "443";
	std::string target = "/dns-query";
	// Optional numeric address to connect to, while retaining server for TLS and Host.
	std::string connectAddress;
	// Optional PEM CA bundle; when empty, OpenSSL's default trust paths are used.
	std::string				  caFile;
	std::chrono::milliseconds timeout{ 10000 };
	std::size_t				  maxResponseSize = 65535;
};

// DNS-over-HTTPS resolver using RFC 8484 POST requests and Boost.Beast.
// Hostnames passed to async_resolve must be ASCII or IDNA A-labels.
class DohResolver {
public:
	using Tcp			 = boost::asio::ip::tcp;
	using Results		 = Tcp::resolver::results_type;
	using ResolveHandler = std::function<void(boost::system::error_code, Results)>;
	using Executor		 = boost::asio::executor;

	static Result<DohResolver> Make(boost::asio::io_context& context, DohOptions options = {});
	static Result<DohResolver> Make(const Executor& executor, DohOptions options = {});

	DohResolver() = default;
	~DohResolver();
	DohResolver(DohResolver&&) noexcept = default;
	DohResolver& operator=(DohResolver&& other) noexcept;
	DohResolver(const DohResolver&)			   = delete;
	DohResolver& operator=(const DohResolver&) = delete;

	// Aborts outstanding resolutions; the resolver remains usable.
	void cancel() const;
	// Aborts outstanding resolutions and rejects future requests.
	void close() const;
	bool is_open() const noexcept;

	// service must be a numeric TCP port, like tcp::resolver's service argument.
	void async_resolve(const std::string& host, const std::string& service,
		ResolveHandler handler) const;

	template <class CompletionToken>
	auto async_resolve(std::string host, std::string service, CompletionToken&& token) const {
		return boost::asio::async_initiate<CompletionToken,
			void(boost::system::error_code, Results)>(
			[this, host = std::move(host), service = std::move(service)](auto handler) mutable {
				auto completion = std::make_shared<std::decay_t<decltype(handler)>>(std::move(handler));
				async_resolve(host, service,
					ResolveHandler([completion](boost::system::error_code error, Results results) mutable {
						(*completion)(error, std::move(results));
					}));
			},
			token);
	}

private:
	explicit DohResolver(std::shared_ptr<detail::DohResolverState> state);
	std::shared_ptr<detail::DohResolverState> state_;
};

} // namespace net
