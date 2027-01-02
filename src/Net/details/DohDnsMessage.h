#pragma once

#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace net::detail {

bool BuildDnsQuery(const std::string& hostname, std::uint16_t type,
	std::uint16_t id, std::vector<unsigned char>& message);

boost::system::error_code ParseDnsResponse(const std::vector<unsigned char>& message,
	std::uint16_t id, std::uint16_t type, std::vector<boost::asio::ip::address>& addresses);

} // namespace net::detail
