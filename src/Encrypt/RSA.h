#pragma once
#include "Misc/Error.h"
#include "Misc/Macro.h"

#include <openssl/evp.h>
#include <cstdint>
#include <gsl/span>
#include <string>

namespace encrypt {

// Thin RSA-OAEP(SHA-256) wrapper used to wrap the per-run AES log key.
// `pem` is either a public key (Encrypt) or a private key (Decrypt).
class RSA {
public:
	// Parses PEM text without throwing; inspect the result for parse errors.
	static Result<RSA> Make(const std::string& pem);

	~RSA() noexcept;

	DEL_COPY_CTOR(RSA)
	RSA(RSA&& other) noexcept;
	RSA& operator=(RSA&& other) noexcept;

	Result<std::string> Encrypt(gsl::span<const uint8_t> plaintext) const;
	Result<std::string> Decrypt(gsl::span<const uint8_t> ciphertext) const;

	// Size of the RSA ciphertext in bytes; zero when no key is loaded.
	size_t CiphertextSize() const noexcept;

private:
	explicit RSA(EVP_PKEY* key) noexcept;

	EVP_PKEY* key_ = nullptr;
};
} //namespace encrypt
