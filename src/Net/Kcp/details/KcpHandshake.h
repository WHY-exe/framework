#pragma once

#include <boost/system/error_code.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace net::detail {
class KcpHandshake {
public:
	using SendHandler		 = std::function<void(const std::vector<std::uint8_t>&)>;
	using TimeoutHandler	 = std::function<void()>;
	using CloseHandler		 = std::function<void(const boost::system::error_code&)>;
	using EstablishedHandler = std::function<void()>;

	KcpHandshake(bool clientSide, SendHandler send, TimeoutHandler startTimeout,
		CloseHandler close, EstablishedHandler established);

	bool started() const noexcept { return started_; }
	void Begin(std::uint32_t conversation);
	void Handle(const std::vector<std::uint8_t>& message);

private:
	void Send(std::uint8_t type) const;
	void ProtocolError() const;
	void Establish() const;

	bool			   clientSide_;
	bool			   started_	   = false;
	bool			   nonceKnown_ = false;
	std::uint64_t	   nonce_	   = 0;
	SendHandler		   send_;
	TimeoutHandler	   startTimeout_;
	CloseHandler	   close_;
	EstablishedHandler established_;
};
} // namespace net::detail
