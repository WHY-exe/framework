#include "DohDnsMessage.h"

#include <boost/asio/error.hpp>

#include <cstddef>

namespace net::detail {
namespace {

std::uint16_t ReadU16(const std::vector<unsigned char>& bytes, std::size_t offset) {
	return static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[offset]) << 8) |
		static_cast<std::uint16_t>(bytes[offset + 1]));
}

bool SkipName(const std::vector<unsigned char>& bytes, std::size_t& offset) {
	std::size_t cursor = offset;
	std::size_t end	   = offset;
	bool		jumped = false;
	std::size_t jumps  = 0;
	while (cursor < bytes.size()) {
		const auto length = bytes[cursor++];
		if ((length & 0xC0) == 0xC0) {
			if (cursor >= bytes.size() || ++jumps > 128) {
				return false;
			}
			const auto pointer = static_cast<std::size_t>(((length & 0x3F) << 8) | bytes[cursor++]);
			if (pointer >= bytes.size()) {
				return false;
			}
			if (!jumped) {
				end	   = cursor;
				jumped = true;
			}
			cursor = pointer;
			continue;
		}
		if ((length & 0xC0) != 0 || length > 63) {
			return false;
		}
		if (length == 0) {
			offset = jumped ? end : cursor;
			return true;
		}
		if (cursor + length > bytes.size()) {
			return false;
		}
		cursor += length;
	}
	return false;
}

} // namespace

bool BuildDnsQuery(const std::string& hostname, std::uint16_t type,
	std::uint16_t id, std::vector<unsigned char>& message) {
	message.clear();
	if (hostname.empty() || hostname.size() > 253 || (type != 1 && type != 28)) {
		return false;
	}

	message.reserve(12 + hostname.size() + 6);
	message.push_back(static_cast<unsigned char>(id >> 8));
	message.push_back(static_cast<unsigned char>(id));
	message.push_back(0x01); // Recursion desired.
	message.push_back(0x00);
	message.push_back(0x00);
	message.push_back(0x01); // One question.
	message.insert(message.end(), 6, 0);

	std::size_t label_start = 0;
	for (std::size_t i = 0; i <= hostname.size(); ++i) {
		if (i != hostname.size() && hostname[i] != '.') {
			continue;
		}
		const auto label_length = i - label_start;
		if (label_length == 0 || label_length > 63) {
			// A single trailing dot is permitted for a fully-qualified name.
			if (label_length == 0 && i == hostname.size() && i != 0 && hostname[i - 1] == '.') {
				break;
			}
			return false;
		}
		message.push_back(static_cast<unsigned char>(label_length));
		for (std::size_t j = label_start; j < i; ++j) {
			const auto ch = static_cast<unsigned char>(hostname[j]);
			if (ch <= 0x20 || ch > 0x7e) {
				return false; // Callers should pass an IDNA A-label.
			}
			message.push_back(ch);
		}
		label_start = i + 1;
	}
	message.push_back(0);
	message.push_back(static_cast<unsigned char>(type >> 8));
	message.push_back(static_cast<unsigned char>(type));
	message.push_back(0x00);
	message.push_back(0x01); // Internet class.
	return true;
}

boost::system::error_code ParseDnsResponse(const std::vector<unsigned char>& message,
	std::uint16_t id, std::uint16_t type, std::vector<boost::asio::ip::address>& addresses) {
	addresses.clear();
	if (message.size() < 12 || ReadU16(message, 0) != id ||
		(message[2] & 0x80) == 0 || (message[2] & 0x78) != 0 ||
		(message[2] & 0x02) != 0) {
		return boost::asio::error::message_size;
	}
	const auto response_code = message[3] & 0x0f;
	if (response_code != 0 && response_code != 3) {
		return boost::asio::error::host_not_found;
	}

	const auto questions = ReadU16(message, 4);
	const auto answers	 = ReadU16(message, 6);
	if (questions != 1) {
		return boost::asio::error::message_size;
	}
	std::size_t offset = 12;
	for (std::uint16_t i = 0; i < questions; ++i) {
		if (!SkipName(message, offset) || offset + 4 > message.size()) {
			return boost::asio::error::message_size;
		}
		if (ReadU16(message, offset) != type || ReadU16(message, offset + 2) != 1) {
			return boost::asio::error::message_size;
		}
		offset += 4;
	}

	for (std::uint16_t i = 0; i < answers; ++i) {
		if (!SkipName(message, offset) || offset + 10 > message.size()) {
			return boost::asio::error::message_size;
		}
		const auto record_type	= ReadU16(message, offset);
		const auto record_class = ReadU16(message, offset + 2);
		const auto data_length	= ReadU16(message, offset + 8);
		offset += 10;
		if (offset + data_length > message.size()) {
			return boost::asio::error::message_size;
		}
		if (record_class == 1 && record_type == type &&
			((type == 1 && data_length == 4) || (type == 28 && data_length == 16))) {
			boost::asio::ip::address_v4::bytes_type v4{};
			boost::asio::ip::address_v6::bytes_type v6{};
			if (type == 1) {
				for (std::size_t j = 0; j < v4.size(); ++j) {
					v4[j] = message[offset + j];
				}
				addresses.emplace_back(boost::asio::ip::address_v4(v4));
			} else {
				for (std::size_t j = 0; j < v6.size(); ++j) {
					v6[j] = message[offset + j];
				}
				addresses.emplace_back(boost::asio::ip::address_v6(v6));
			}
		}
		offset += data_length;
	}
	return {};
}

} // namespace net::detail
