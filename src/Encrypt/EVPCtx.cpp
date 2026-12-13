#include "EVPCtx.h"
#include <utility>

namespace encrypt {

EVPCtx::EVPCtx() noexcept {
	if (ctx_ == nullptr) {
		ctx_ = EVP_CIPHER_CTX_new();
	}
}

EVPCtx::~EVPCtx() noexcept {
	if (ctx_ != nullptr) {
		EVP_CIPHER_CTX_free(ctx_);
	}
}

EVPCtx::EVPCtx(EVPCtx&& other) noexcept
	: ctx_(std::exchange(other.ctx_, nullptr)) {
}

EVPCtx& EVPCtx::operator=(EVPCtx&& other) noexcept {
	if (this != &other) {
		if (ctx_ != nullptr) {
			EVP_CIPHER_CTX_free(ctx_);
		}
		ctx_ = std::exchange(other.ctx_, nullptr);
	}
	return *this;
}

EVP_CIPHER_CTX* EVPCtx::Ctx() noexcept {
	return ctx_;
}
} //namespace encrypt
