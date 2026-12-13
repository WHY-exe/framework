#pragma once
#include <spdlog/common.h>
#include <cstddef>
#include <string>

#include "Misc/Error.h"

namespace spdlog {
// Owns the per-run AES-256 key/IV and the RSA-wrapped copy written into the log header.
//
// An encrypted sink writes `base.<created-time>[.<index>].ext`, where created-time is
// `YYYYMMDD-HHMMSS-mmm` (local time, plus a `-N` suffix on a name collision). Each run
// therefore gets its own file without exposing any key material in the name.
//
// Header (all integers big-endian):
//   magic[4] | version u8 | key_alg u8 | cipher u8 | reserved u8
//          | iv[16] | wrapped_key_size u16 | wrapped_key[wrapped_key_size]
// Record (all integers big-endian):
//   ciphertext_size u32 | ciphertext[ciphertext_size]
//
// Records are framed so each one is an independent AES-256-CBC operation with the
// header IV, which keeps rotated files and appended records self-contained.
class EncryptionConfig {
public:
	static constexpr size_t k_aes_key_size	  = 32;
	static constexpr size_t k_aes_cbc_iv_size = 16;

	// `public_key` accepts either PEM text or a path to a PEM public key file.
	// Never throws; inspect the result instead.
	static Result<EncryptionConfig> Make(std::string public_key, filename_t filename, bool enabled);

	// Serializes one framed record: ciphertext_size u32 | ciphertext.
	static Result<std::string> MakeRecord(const std::string& ciphertext);

	const std::string& GetIV() const;
	const std::string& GetKey() const;
	const std::string& GetHeader() const;
	const filename_t&  GetFileName() const;

	explicit operator bool() const noexcept {
		return enable_;
	}

private:
	EncryptionConfig(filename_t filename, bool enabled) noexcept;
	static filename_t		   ToFilenameString(const std::string& value);
	static std::string		   CreatedStamp();
	static filename_t		   MakeRunPath(const filename_t& filename, const std::string& stamp);
	static Result<std::string> GenRandom(size_t size);

private:
	filename_t	filename_;
	std::string iv_;
	std::string key_;
	std::string header_;
	bool		enable_ = false;
};
} //namespace spdlog
