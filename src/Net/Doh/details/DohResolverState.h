#pragma once

#include "Net/Doh/DohResolver.h"

#include <boost/asio/ssl/context.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace net::detail {

class DohOperation;

struct DohResolverState {
	DohResolverState(DohResolver::Executor executorValue, DohOptions optionsValue,
		std::shared_ptr<boost::asio::ssl::context> sslContextValue, unsigned short serverPortValue)
		: executor(std::move(executorValue))
		, options(std::move(optionsValue))
		, sslContext(std::move(sslContextValue))
		, serverPort(serverPortValue) {}

	DohResolver::Executor					   executor;
	DohOptions								   options;
	std::shared_ptr<boost::asio::ssl::context> sslContext;
	unsigned short							   serverPort;

	bool RegisterOperation(const std::shared_ptr<DohOperation>& operation);
	void UnregisterOperation(const DohOperation* operation);
	void CancelOperations(bool closeResolver);
	bool IsOpen() const;

private:
	mutable std::mutex						 operationsMutex_;
	std::vector<std::weak_ptr<DohOperation>> operations_;
	bool									 closed_ = false;
};

void StartDohOperation(const std::shared_ptr<DohResolverState>& state,
	std::string host, unsigned short service, DohResolver::ResolveHandler handler);

} // namespace net::detail
