#include "Aes.h"
#include "SSLErr.h"
#include <limits>
#include <utility>

namespace encrypt {

using namespace boost::system;

Result<AES> AES::Make(std::string key, std::string iv) {
	if (key.size() != k_key_size || iv.size() != k_iv_size) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument),
			"AES-256-CBC requires a 32-byte key and a 16-byte iv");
	}
	return AES(std::move(key), std::move(iv));
}

AES::AES(std::string key, std::string iv) noexcept
	: key_(std::move(key))
	, iv_(std::move(iv)) {
}

Result<gsl::span<uint8_t>> AES::Encrypt(gsl::span<const uint8_t> input, gsl::span<uint8_t> output) {
	if (ctx_.Ctx() == nullptr) {
		return MAKE_EC(sslerr::MakeEc(sslerr::Errc::invalid_context));
	}

	const EVP_CIPHER* cipher   = EVP_aes_256_cbc();
	const size_t	  required = GetRequireBufferSize(cipher, input.size());

	if (output.size() < required) {
		return MAKE_EC(sslerr::MakeEc(sslerr::Errc::buffer_too_small));
	}
	if (input.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
		return MAKE_EC(errc::make_error_code(errc::value_too_large));
	}

	const int input_size = static_cast<int>(input.size());
	int		  len		 = 0;
	int		  total		 = 0;
	if (EVP_EncryptInit_ex(ctx_.Ctx(), cipher, nullptr, (uint8_t*)key_.data(), (uint8_t*)iv_.data()) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (EVP_EncryptUpdate(ctx_.Ctx(), output.data(), &len, input.data(), input_size) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	total += len;

	if (EVP_EncryptFinal_ex(ctx_.Ctx(), output.data() + total, &len) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	total += len;
	return output.subspan(0, total);
}

Result<gsl::span<uint8_t>> AES::Decrypt(gsl::span<const uint8_t> input, gsl::span<uint8_t> output) {
	if (ctx_.Ctx() == nullptr) {
		return MAKE_EC(sslerr::MakeEc(sslerr::Errc::invalid_context));
	}

	const EVP_CIPHER* cipher = EVP_aes_256_cbc();
	if (output.size() < input.size()) {
		return MAKE_EC(sslerr::MakeEc(sslerr::Errc::buffer_too_small));
	}
	if (input.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
		return MAKE_EC(errc::make_error_code(errc::value_too_large));
	}

	const int input_size = static_cast<int>(input.size());
	int		  len		 = 0;
	int		  total		 = 0;
	if (EVP_DecryptInit_ex(ctx_.Ctx(), cipher, nullptr, (uint8_t*)key_.data(), (uint8_t*)iv_.data()) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (EVP_DecryptUpdate(ctx_.Ctx(), output.data(), &len, input.data(), input_size) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	total += len;

	if (EVP_DecryptFinal_ex(ctx_.Ctx(), output.data() + total, &len) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	total += len;
	return output.subspan(0, total);
}

size_t AES::GetRequireBufferSize(const EVP_CIPHER* cipher, size_t original) noexcept {
	const int	 block_size = EVP_CIPHER_block_size(cipher);
	const size_t required	= ((original / block_size) + 1) * block_size;
	return required;
}

size_t AES::GetRequireBufferSize(size_t original) noexcept {
	auto cipher = EVP_aes_256_cbc();
	return GetRequireBufferSize(cipher, original);
}
} //namespace encrypt
