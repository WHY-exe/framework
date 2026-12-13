// Copyright(c) 2015-present, Gabi Melman & spdlog contributors.
// Distributed under the MIT License (http://opensource.org/licenses/MIT)
#include "RotationFileSinkEx.h"

#include <spdlog/common.h>
#include <spdlog/details/file_helper.h>
#include <spdlog/fmt/fmt.h>

#include <ctime>
#include <string>
#include <utility>

namespace spdlog {
namespace sinks {
namespace {
EncryptionConfig LoadEncryptionConfig(std::string public_key, const filename_t& filename, bool encrypt_enable) {
	auto config = EncryptionConfig::Make(std::move(public_key), filename, encrypt_enable);
	if (!config) {
		throw spdlog_ex("failed to initialize log encryption: " + config.error()->Message());
	}
	return std::move(*config);
}
} //namespace

template <typename Mutex>
SPDLOG_INLINE RotationFileSinkEx<Mutex>::RotationFileSinkEx(
	filename_t				   base_filename,
	std::size_t				   max_size,
	std::size_t				   max_files,
	bool					   rotate_on_open,
	const file_event_handlers& event_handlers,
	bool					   encrypt_enable,
	std::string				   public_key)
	: RotationFileSinkEx(max_size, max_files, rotate_on_open, event_handlers,
		  LoadEncryptionConfig(std::move(public_key), base_filename, encrypt_enable)) {
}

template <typename Mutex>
SPDLOG_INLINE RotationFileSinkEx<Mutex>::RotationFileSinkEx(
	std::size_t				   max_size,
	std::size_t				   max_files,
	bool					   rotate_on_open,
	const file_event_handlers& event_handlers,
	EncryptionConfig		   enc_config)
	: rotating_file_sink<Mutex>(enc_config.GetFileName(), max_size, max_files, rotate_on_open, event_handlers)
	, size_limit_(max_size) {
	if (enc_config) {
		auto aes = encrypt::AES::Make(enc_config.GetKey(), enc_config.GetIV());
		if (!aes) {
			throw spdlog_ex("failed to initialize log encryption: " + aes.error()->Message());
		}
		aes_	= std::make_unique<encrypt::AES>(std::move(*aes));
		header_ = enc_config.GetHeader();
	}
}

template <typename Mutex>
SPDLOG_INLINE void RotationFileSinkEx<Mutex>::sink_it_(const details::log_msg& msg) {
	memory_buf_t formatted;
	base_sink<Mutex>::formatter_->format(msg, formatted);

	const size_t current_size = rotating_file_sink<Mutex>::get_current_size();

	memory_buf_t output;
	if (aes_ == nullptr) {
		output = std::move(formatted);
	} else {
		std::string ciphertext(encrypt::AES::GetRequireBufferSize(formatted.size()), '\0');
		auto		ret = aes_->Encrypt(
			   gsl::span<const uint8_t>(reinterpret_cast<const uint8_t*>(formatted.data()), formatted.size()),
			   gsl::span<uint8_t>(reinterpret_cast<uint8_t*>(ciphertext.data()), ciphertext.size()));
		if (!ret) {
			throw spdlog_ex("log encryption failed: " + ret.error()->Message());
		}
		ciphertext.resize(ret->size());

		auto record = EncryptionConfig::MakeRecord(ciphertext);
		if (!record) {
			throw spdlog_ex("log encryption failed: " + record.error()->Message());
		}

		// A rotated file starts empty and needs its own header. Rotation happens inside
		// to_file(), before the write, so predict it from the size of the record alone.
		const bool needs_header = !header_.empty() && (current_size == 0 || current_size + record->size() > size_limit_);

		output.reserve((needs_header ? header_.size() : 0) + record->size());
		if (needs_header) {
			output.append(header_.data(), header_.data() + header_.size());
		}
		output.append(record->data(), record->data() + record->size());
	}

	const size_t new_size = current_size + output.size();
	rotating_file_sink<Mutex>::to_file(std::move(output), new_size);
}

template <typename Mutex>
SPDLOG_INLINE void RotationFileSinkEx<Mutex>::flush_() {
	rotating_file_sink<Mutex>::flush_();
}

} // namespace sinks
} // namespace spdlog

template class SPDLOG_API spdlog::sinks::RotationFileSinkEx<std::mutex>;
template class SPDLOG_API spdlog::sinks::RotationFileSinkEx<spdlog::details::null_mutex>;
