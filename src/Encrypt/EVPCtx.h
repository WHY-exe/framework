#pragma once
#include "Misc/Macro.h"
#include <openssl/evp.h>


namespace encrypt {

class EVPCtx {
public:
	EVPCtx() noexcept;
	~EVPCtx() noexcept;

	DEFAULT_COPY_CTOR(EVPCtx);
	DEFAULT_MOVE_CTOR(EVPCtx);

	EVP_CIPHER_CTX* Ctx() noexcept;

private:
	EVP_CIPHER_CTX* ctx_ = nullptr;
};
} //namespace encrypt
