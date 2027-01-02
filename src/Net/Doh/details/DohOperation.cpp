#include "DohOperation.h"

#include "DohDnsMessage.h"
#include "../../details/InvokeHandler.h"

#include <boost/asio/bind_executor.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/ssl/rfc2818_verification.hpp>
#include <boost/beast/http.hpp>

#include <openssl/rand.h>
#include <openssl/ssl.h>

#include <algorithm>
#include <array>
#include <exception>
#include <utility>
#include <vector>

namespace net::detail {
namespace {
namespace asio	= boost::asio;
namespace beast = boost::beast;
namespace http	= beast::http;
using Tcp		= DohResolver::Tcp;
} // namespace

DohOperation::DohOperation(std::shared_ptr<DohResolverState> state, std::string host,
	unsigned short service, DohResolver::ResolveHandler handler)
	: state_(std::move(state))
	, strand_(asio::make_strand(state_->executor))
	, resolver_(strand_)
	, stream_(std::make_unique<Stream>(strand_, *state_->sslContext))
	, timer_(strand_)
	, host_(std::move(host))
	, service_(service)
	, handler_(std::move(handler)) {}

void DohOperation::Start() {
	auto self = shared_from_this();
	try {
		asio::post(strand_, [self] {
			if (self->finished_) {
				return;
			}
			self->timer_.expires_after(self->state_->options.timeout);
			self->timer_.async_wait(asio::bind_executor(self->strand_, [self](const boost::system::error_code& error) {
				if (!error) {
					self->resolver_.cancel();
					boost::system::error_code ignored;
					beast::get_lowest_layer(*self->stream_).socket().cancel(ignored);
					self->Finish(asio::error::timed_out);
				}
			}));
			self->ResolveDohServer();
		});
	} catch (const boost::system::system_error& error) {
		Finish(error.code());
	} catch (const std::bad_alloc&) {
		Finish(boost::system::errc::make_error_code(boost::system::errc::not_enough_memory));
	} catch (const std::exception&) {
		Finish(boost::asio::error::fault);
	}
}

void DohOperation::Cancel() {
	auto self = shared_from_this();
	asio::post(strand_, [self] {
		if (self->finished_) {
			return;
		}
		self->resolver_.cancel();
		boost::system::error_code ignored;
		beast::get_lowest_layer(*self->stream_).socket().cancel(ignored);
		self->Finish(asio::error::operation_aborted);
	});
}

void DohOperation::Abort() {
	Finish(asio::error::operation_aborted);
}

void DohOperation::ResolveDohServer() {
	if (!state_->options.connectAddress.empty()) {
		boost::system::error_code error;
		const auto				  address = asio::ip::make_address(state_->options.connectAddress, error);
		if (error) {
			Finish(error);
			return;
		}
		endpoints_.assign(1, Tcp::endpoint(address, state_->serverPort));
		Connect();
		return;
	}

	auto self = shared_from_this();
	resolver_.async_resolve(state_->options.server, state_->options.port,
		asio::bind_executor(strand_, [self](const boost::system::error_code& error, const Tcp::resolver::results_type& endpoints) {
			if (self->finished_) {
				return;
			}
			if (error) {
				self->Finish(error);
				return;
			}
			self->endpoints_.clear();
			for (const auto& endpoint : endpoints) {
				self->endpoints_.push_back(endpoint.endpoint());
			}
			self->Connect();
		}));
}

void DohOperation::Connect() {
	auto self = shared_from_this();
	beast::get_lowest_layer(*stream_).expires_after(state_->options.timeout);
	beast::get_lowest_layer(*stream_).async_connect(endpoints_,
		asio::bind_executor(strand_, [self](const boost::system::error_code& error, const Tcp::endpoint&) {
			if (self->finished_) {
				return;
			}
			if (error) {
				self->Finish(error);
				return;
			}
			self->BeginTls();
		}));
}

void DohOperation::BeginTls() {
	if (finished_) {
		return;
	}
	if (SSL_set_tlsext_host_name(stream_->native_handle(), state_->options.server.c_str()) != 1) {
		Finish(asio::error::operation_not_supported);
		return;
	}
	stream_->set_verify_callback(asio::ssl::rfc2818_verification(state_->options.server));
	beast::get_lowest_layer(*stream_).expires_after(state_->options.timeout);
	auto self = shared_from_this();
	stream_->async_handshake(asio::ssl::stream_base::client,
		asio::bind_executor(strand_, [self](const boost::system::error_code& error) {
			if (self->finished_) {
				return;
			}
			if (error) {
				self->Finish(error);
				return;
			}
			self->Query(self->queryType_);
		}));
}

void DohOperation::Query(std::uint16_t type) {
	if (finished_) {
		return;
	}
	std::array<unsigned char, 2> random_id{};
	if (RAND_bytes(random_id.data(), static_cast<int>(random_id.size())) != 1) {
		Finish(asio::error::fault);
		return;
	}
	const auto id = static_cast<std::uint16_t>(
		(static_cast<std::uint16_t>(random_id[0]) << 8) | random_id[1]);
	std::vector<unsigned char> dns_query;
	if (!BuildDnsQuery(host_, type, id, dns_query)) {
		Finish(asio::error::invalid_argument);
		return;
	}

	request_ = {};
	request_.version(11);
	request_.method(http::verb::post);
	request_.target(state_->options.target);
	auto host_header = state_->options.server;
	if (state_->options.port != "443") {
		host_header += ":" + state_->options.port;
	}
	request_.set(http::field::host, host_header);
	request_.set(http::field::user_agent, "framework-doh/1.0");
	request_.set(http::field::content_type, "application/dns-message");
	request_.set(http::field::accept, "application/dns-message");
	request_.body().assign(reinterpret_cast<const char*>(dns_query.data()), dns_query.size());
	request_.prepare_payload();
	beast::get_lowest_layer(*stream_).expires_after(state_->options.timeout);

	auto self = shared_from_this();
	http::async_write(*stream_, request_,
		asio::bind_executor(strand_, [self, id, type](const boost::system::error_code& error, std::size_t) {
			if (self->finished_) {
				return;
			}
			if (error) {
				self->Finish(error);
				return;
			}
			self->ReadResponse(id, type);
		}));
}

void DohOperation::ReadResponse(std::uint16_t id, std::uint16_t type) {
	parser_ = std::make_unique<HttpResponseParser>();
	parser_->body_limit(state_->options.maxResponseSize);
	auto self = shared_from_this();
	http::async_read(*stream_, buffer_, *parser_,
		asio::bind_executor(strand_, [self, id, type](const boost::system::error_code& error, std::size_t) {
			if (self->finished_) {
				return;
			}
			if (error) {
				self->Finish(error);
				return;
			}
			self->response_ = self->parser_->release();
			self->parser_.reset();
			self->HandleResponse(id, type);
		}));
}

void DohOperation::HandleResponse(std::uint16_t id, std::uint16_t type) {
	if (response_.result() != http::status::ok) {
		Finish(boost::system::errc::make_error_code(boost::system::errc::protocol_error));
		return;
	}
	auto content_type = response_[http::field::content_type];
	if (content_type.size() < 23 ||
		!beast::iequals(content_type.substr(0, 23), "application/dns-message") ||
		(content_type.size() > 23 && content_type[23] != ';' && content_type[23] != ' ' &&
			content_type[23] != '\t')) {
		Finish(asio::error::invalid_argument);
		return;
	}
	const auto*					   body_data = reinterpret_cast<const unsigned char*>(response_.body().data());
	std::vector<unsigned char>	   dns_response(body_data, body_data + response_.body().size());
	std::vector<asio::ip::address> addresses;
	const auto					   parse_error = ParseDnsResponse(dns_response, id, type, addresses);
	if (parse_error) {
		Finish(parse_error);
		return;
	}
	for (const auto& address : addresses) {
		const auto exists = std::find_if(results_.begin(), results_.end(),
			[&address](const Tcp::endpoint& endpoint) { return endpoint.address() == address; });
		if (exists == results_.end()) {
			results_.emplace_back(address, service_);
		}
	}
	if (type == 1) {
		queryType_ = 28;
		buffer_.consume(buffer_.size());
		boost::system::error_code ignored;
		beast::get_lowest_layer(*stream_).socket().close(ignored);
		try {
			stream_ = std::make_unique<Stream>(strand_, *state_->sslContext);
			ResolveDohServer();
		} catch (const std::bad_alloc&) {
			Finish(boost::system::errc::make_error_code(boost::system::errc::not_enough_memory));
		} catch (const std::exception&) {
			Finish(boost::asio::error::fault);
		}
		return;
	}
	if (results_.empty()) {
		Finish(asio::error::host_not_found);
		return;
	}
	Finish({});
}

void DohOperation::Finish(const boost::system::error_code& error) {
	if (finished_) {
		return;
	}
	auto				 completion_error = error;
	DohResolver::Results resolved;
	if (!completion_error) {
		try {
			resolved = DohResolver::Results::create(
				results_.begin(), results_.end(), host_, std::to_string(service_));
		} catch (const std::bad_alloc&) {
			completion_error =
				boost::system::errc::make_error_code(boost::system::errc::not_enough_memory);
		} catch (const std::exception&) {
			completion_error = boost::asio::error::fault;
		}
	}
	finished_ = true;
	boost::system::error_code ignored;
	timer_.cancel(ignored);
	resolver_.cancel();
	state_->UnregisterOperation(this);
	auto handler = std::move(handler_);
	InvokeHandler(handler, completion_error, std::move(resolved));
}

bool DohResolverState::RegisterOperation(const std::shared_ptr<DohOperation>& operation) {
	std::lock_guard<std::mutex> lock(operationsMutex_);
	if (closed_) {
		return false;
	}
	operations_.erase(std::remove_if(operations_.begin(), operations_.end(),
						  [](const std::weak_ptr<DohOperation>& entry) { return entry.expired(); }),
		operations_.end());
	operations_.emplace_back(operation);
	return true;
}

void DohResolverState::UnregisterOperation(const DohOperation* operation) {
	std::lock_guard<std::mutex> lock(operationsMutex_);
	operations_.erase(std::remove_if(operations_.begin(), operations_.end(),
						  [operation](const std::weak_ptr<DohOperation>& entry) {
							  auto active = entry.lock();
							  return !active || active.get() == operation;
						  }),
		operations_.end());
}

void DohResolverState::CancelOperations(bool closeResolver) {
	std::lock_guard<std::mutex> lock(operationsMutex_);
	if (closeResolver) {
		closed_ = true;
	}
	operations_.erase(std::remove_if(operations_.begin(), operations_.end(),
						  [](const std::weak_ptr<DohOperation>& entry) {
							  auto operation = entry.lock();
							  if (!operation) {
								  return true;
							  }
							  operation->Cancel();
							  return false;
						  }),
		operations_.end());
}

bool DohResolverState::IsOpen() const {
	std::lock_guard<std::mutex> lock(operationsMutex_);
	return !closed_;
}

void StartDohOperation(const std::shared_ptr<DohResolverState>& state,
	std::string host, unsigned short service, DohResolver::ResolveHandler handler) {
	auto operation = std::make_shared<DohOperation>(
		state, std::move(host), service, std::move(handler));
	if (!state->RegisterOperation(operation)) {
		operation->Abort();
		return;
	}
	operation->Start();
}

} // namespace net::detail
