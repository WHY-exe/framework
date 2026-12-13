#pragma once
#include "Misc/Macro.h"
#include <openssl/evp.h>

namespace encrypt {

class EVPCtx {
public:
	EVPCtx() noexcept;
	~EVPCtx() noexcept;

	DEL_COPY_CTOR(EVPCtx)
	EVPCtx(EVPCtx&& other) noexcept;
	EVPCtx& operator=(EVPCtx&& other) noexcept;

	EVP_CIPHER_CTX* Ctx() noexcept;

private:
	EVP_CIPHER_CTX* ctx_ = nullptr;
};
} //namespace encrypt
