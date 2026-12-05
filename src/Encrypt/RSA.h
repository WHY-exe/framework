#pragma once
#include "EVPCtx.h"
#include <gsl/span>
#include <string>

#include "Misc/Error.h"

namespace encrypt {
class RSA {
public:
	Result<gsl::span<uint8_t>> Encrypt(std::string pub_key, gsl::span<const uint8_t> input, gsl::span<uint8_t> output);
	Result<gsl::span<uint8_t>> Decrypt(std::string pri_key, gsl::span<const uint8_t> input, gsl::span<uint8_t> output);

private:
    EVPCtx ctx_;
};
} //namespace encrypt
