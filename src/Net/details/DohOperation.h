#pragma once

#include "DohResolverState.h"

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace net::detail {

class DohOperation : public std::enable_shared_from_this<DohOperation> {
public:
	DohOperation(std::shared_ptr<DohResolverState> state, std::string host,
		unsigned short service, DohResolver::ResolveHandler handler);
	void Start();
	void Cancel();
	void Abort();

private:
	using Tcp				 = DohResolver::Tcp;
	using Strand			 = boost::asio::strand<DohResolver::Executor>;
	using Stream			 = boost::beast::ssl_stream<boost::beast::tcp_stream>;
	using HttpRequest		 = boost::beast::http::request<boost::beast::http::string_body>;
	using HttpResponse		 = boost::beast::http::response<boost::beast::http::string_body>;
	using HttpResponseParser = boost::beast::http::response_parser<boost::beast::http::string_body>;

	void ResolveDohServer();
	void Connect();
	void BeginTls();
	void Query(std::uint16_t type);
	void ReadResponse(std::uint16_t id, std::uint16_t type);
	void HandleResponse(std::uint16_t id, std::uint16_t type);
	void Finish(const boost::system::error_code& error);

	std::shared_ptr<DohResolverState>	state_;
	Strand								strand_;
	Tcp::resolver						resolver_;
	std::vector<Tcp::endpoint>			endpoints_;
	std::unique_ptr<Stream>				stream_;
	boost::asio::steady_timer			timer_;
	std::string							host_;
	unsigned short						service_;
	DohResolver::ResolveHandler			handler_;
	boost::beast::flat_buffer			buffer_;
	HttpRequest							request_;
	std::unique_ptr<HttpResponseParser> parser_;
	HttpResponse						response_;
	std::vector<Tcp::endpoint>			results_;
	std::uint16_t						queryType_ = 1;
	bool								finished_  = false;
};

void StartDohOperation(const std::shared_ptr<DohResolverState>& state,
	std::string host, unsigned short service, DohResolver::ResolveHandler handler);

} // namespace net::detail
