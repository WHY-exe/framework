#include "KcpFec.h"

#include <fec.h>

namespace net::detail {
namespace {
struct CallbackContext {
	const KcpFec::PacketHandler* handler;
};

int EmitPacket(void* user, const std::uint8_t* data, std::size_t size) {
	const auto* context = static_cast<const CallbackContext*>(user);
	return (*context->handler)(data, size);
}
} // namespace

KcpFec::KcpFec(std::size_t dataShards, std::size_t parityShards) {
	enabled_ = dataShards != 0 || parityShards != 0;
	if (dataShards == 0 || parityShards == 0 || dataShards > 255 || parityShards > 255 ||
		dataShards + parityShards > 256) {
		return;
	}
	encoder_ = fec_create(static_cast<int>(dataShards), static_cast<int>(parityShards));
}

KcpFec::~KcpFec() {
	fec_destroy(decoder_);
	fec_destroy(encoder_);
}

bool KcpFec::IsValid() const noexcept {
	return !enabled_ || encoder_ != nullptr;
}

int KcpFec::Encode(const char* data, std::size_t size, const PacketHandler& output) {
	if (!encoder_) {
		return output(reinterpret_cast<const std::uint8_t*>(data), size);
	}
	CallbackContext context{ &output };
	return fec_encode(encoder_, reinterpret_cast<const std::uint8_t*>(data), size,
		EmitPacket, &context);
}

int KcpFec::Decode(const char* data, std::size_t size, std::uint32_t now, const PacketHandler& input) {
	if (!IsFecPacket(data, size)) {
		return input(reinterpret_cast<const std::uint8_t*>(data), size);
	}
	if (!decoder_) {
		decoder_ = fec_create(1, 1);
		if (!decoder_) {
			return -1;
		}
	}
	CallbackContext context{ &input };
	return fec_input(decoder_, reinterpret_cast<const std::uint8_t*>(data), size, now,
		EmitPacket, &context);
}

bool KcpFec::IsFecPacket(const char* data, std::size_t size) noexcept {
	if (!data || size < FEC_DATA_HEADER_SIZE) {
		return false;
	}
	const auto type = static_cast<std::uint8_t>(data[4]);
	return data[5] == 0 && (type == FEC_TYPE_DATA || type == FEC_TYPE_PARITY);
}
} // namespace net::detail
