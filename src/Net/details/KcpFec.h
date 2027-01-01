#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

struct fec;

namespace net::detail {
class KcpFec {
public:
	using PacketHandler = std::function<int(const std::uint8_t*, std::size_t)>;

	KcpFec(std::size_t dataShards, std::size_t parityShards);
	KcpFec(const KcpFec&)			 = delete;
	KcpFec& operator=(const KcpFec&) = delete;
	KcpFec(KcpFec&&)				 = delete;
	KcpFec& operator=(KcpFec&&)		 = delete;
	~KcpFec();

	bool		IsValid() const noexcept;
	bool		IsEnabled() const noexcept { return encoder_ != nullptr; }
	int			Encode(const char* data, std::size_t size, const PacketHandler& output);
	int			Decode(const char* data, std::size_t size, std::uint32_t now, const PacketHandler& input);
	static bool IsFecPacket(const char* data, std::size_t size) noexcept;

private:
	bool enabled_ = false;
	fec* encoder_ = nullptr;
	fec* decoder_ = nullptr;
};
} // namespace net::detail
