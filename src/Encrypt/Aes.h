#pragma once
#include "EVPCtx.h"
#include "Misc/Error.h"
#include "Misc/Macro.h"
#include <gsl/span>
#include <string>

namespace encrypt {
class AES {
public:
	static constexpr size_t k_key_size = 32;
	static constexpr size_t k_iv_size  = 16;

	// Validates key/IV sizes without throwing; inspect the result for errors.
	static Result<AES> Make(std::string key, std::string iv);

	DEL_COPY_CTOR(AES)
	DEFAULT_MOVE_CTOR(AES);
	~AES() noexcept = default;

	Result<gsl::span<uint8_t>> Encrypt(gsl::span<const uint8_t> input, gsl::span<uint8_t> output);
	Result<gsl::span<uint8_t>> Decrypt(gsl::span<const uint8_t> input, gsl::span<uint8_t> output);
	static size_t			   GetRequireBufferSize(size_t original) noexcept;

private:
	// Requires raw AES-256 key material (32 bytes) and a raw CBC IV (16 bytes).
	AES(std::string key, std::string iv) noexcept;

	static size_t GetRequireBufferSize(const EVP_CIPHER* cipher, size_t original) noexcept;

private:
	EVPCtx		ctx_;
	std::string key_;
	std::string iv_;
};
} //namespace encrypt
