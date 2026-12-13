#include "RSA.h"
#include "SSLErr.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <memory>
#include <utility>

namespace encrypt {
namespace {
using BioPtr	 = std::unique_ptr<BIO, decltype(&BIO_free)>;
using PkeyCtxPtr = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;

Result<BioPtr> MakeMemoryBio(const std::string& pem) {
	BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
	if (bio == nullptr) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	return BioPtr(bio, &BIO_free);
}

int ConfigureOaep(EVP_PKEY_CTX* ctx) {
	if (EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_OAEP_PADDING) <= 0) {
		return 0;
	}
	if (EVP_PKEY_CTX_set_rsa_oaep_md(ctx, EVP_sha256()) <= 0) {
		return 0;
	}
	return EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, EVP_sha256());
}
} //namespace

RSA::RSA(EVP_PKEY* key) noexcept
	: key_(key) {
}

Result<RSA> RSA::Make(const std::string& pem) {
	if (pem.empty()) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "RSA key is empty");
	}

	auto public_bio = MakeMemoryBio(pem);
	if (!public_bio) {
		return tl::make_unexpected(std::move(public_bio.error()));
	}

	EVP_PKEY* key = PEM_read_bio_PUBKEY(public_bio->get(), nullptr, nullptr, nullptr);
	if (key == nullptr) {
		// Not a public key; try a private key so callers can also decrypt in-process.
		auto private_bio = MakeMemoryBio(pem);
		if (!private_bio) {
			return tl::make_unexpected(std::move(private_bio.error()));
		}
		key = PEM_read_bio_PrivateKey(private_bio->get(), nullptr, nullptr, nullptr);
	}
	if (key == nullptr) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "failed to parse RSA key from PEM text");
	}

	// The failed public-key probe above may have left errors in the queue.
	ERR_clear_error();
	return RSA(key);
}

RSA::~RSA() noexcept {
	EVP_PKEY_free(key_);
}

RSA::RSA(RSA&& other) noexcept
	: key_(std::exchange(other.key_, nullptr)) {
}

RSA& RSA::operator=(RSA&& other) noexcept {
	if (this != &other) {
		EVP_PKEY_free(key_);
		key_ = std::exchange(other.key_, nullptr);
	}
	return *this;
}

Result<std::string> RSA::Encrypt(gsl::span<const uint8_t> plaintext) const {
	if (key_ == nullptr) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_context), "RSA public key is not initialized");
	}

	PkeyCtxPtr ctx(EVP_PKEY_CTX_new(key_, nullptr), &EVP_PKEY_CTX_free);
	if (!ctx) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (EVP_PKEY_encrypt_init(ctx.get()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (ConfigureOaep(ctx.get()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}

	size_t output_size = 0;
	if (EVP_PKEY_encrypt(ctx.get(), nullptr, &output_size, plaintext.data(), plaintext.size()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}

	std::string ciphertext(output_size, '\0');
	if (EVP_PKEY_encrypt(ctx.get(),
			reinterpret_cast<unsigned char*>(ciphertext.data()),
			&output_size,
			plaintext.data(),
			plaintext.size()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	ciphertext.resize(output_size);
	return ciphertext;
}

Result<std::string> RSA::Decrypt(gsl::span<const uint8_t> ciphertext) const {
	if (key_ == nullptr) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_context), "RSA private key is not initialized");
	}

	PkeyCtxPtr ctx(EVP_PKEY_CTX_new(key_, nullptr), &EVP_PKEY_CTX_free);
	if (!ctx) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (EVP_PKEY_decrypt_init(ctx.get()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	if (ConfigureOaep(ctx.get()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}

	size_t output_size = 0;
	if (EVP_PKEY_decrypt(ctx.get(), nullptr, &output_size, ciphertext.data(), ciphertext.size()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}

	std::string plaintext(output_size, '\0');
	if (EVP_PKEY_decrypt(ctx.get(),
			reinterpret_cast<unsigned char*>(plaintext.data()),
			&output_size,
			ciphertext.data(),
			ciphertext.size()) <= 0) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	plaintext.resize(output_size);
	return plaintext;
}

size_t RSA::CiphertextSize() const noexcept {
	if (key_ == nullptr) {
		return 0;
	}
	return static_cast<size_t>(EVP_PKEY_size(key_));
}
} //namespace encrypt
