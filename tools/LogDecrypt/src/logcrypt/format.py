"""Binary layout shared by the C++ log writers and the Python tools.

Header (all integers big-endian)::

    magic[4]         b"LGC1"
    version          u8   (1)
    key_algorithm    u8   (1 = RSA-OAEP-SHA256)
    cipher           u8   (1 = AES-256-CBC)
    reserved         u8   (0)
    iv[16]           AES-CBC IV for every record in this file
    wrapped_length   u16  (RSA ciphertext length)
    wrapped_key      raw RSA-OAEP ciphertext of the 32-byte AES key

Every log record that follows the header is framed as::

    ciphertext_length u32
    ciphertext[ciphertext_length]   (AES-256-CBC with PKCS#7 padding)

Records are independent AES operations that all use the header IV, so rotated
files carry the same header and each record decrypts on its own.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from typing import Iterator

MAGIC = b"LGC1"
VERSION = 1
KEY_ALGORITHM_RSA_OAEP_SHA256 = 1
CIPHER_AES_256_CBC = 1
IV_SIZE = 16
AES_KEY_SIZE = 32
BLOCK_SIZE = 16

_HEADER = struct.Struct(">4sBBBB16sH")
_RECORD = struct.Struct(">I")
HEADER_FIXED_SIZE = _HEADER.size
RECORD_PREFIX_SIZE = _RECORD.size


class LogFormatError(ValueError):
    """Raised when a log file does not match the supported format."""


@dataclass(frozen=True, slots=True)
class Header:
    iv: bytes
    wrapped_key: bytes
    body_offset: int


@dataclass(frozen=True, slots=True)
class Record:
    ciphertext: bytes


def build_header(iv: bytes, wrapped_key: bytes) -> bytes:
    """Serialize a header. Primarily used by tests."""
    if len(iv) != IV_SIZE:
        msg = f"header iv must be {IV_SIZE} bytes, got {len(iv)}"
        raise LogFormatError(msg)
    if len(wrapped_key) > 0xFFFF:
        msg = "wrapped key does not fit in the header length field"
        raise LogFormatError(msg)
    return _HEADER.pack(
        MAGIC,
        VERSION,
        KEY_ALGORITHM_RSA_OAEP_SHA256,
        CIPHER_AES_256_CBC,
        0,
        iv,
        len(wrapped_key),
    ) + wrapped_key


def build_record(ciphertext: bytes) -> bytes:
    """Serialize one framed record. Primarily used by tests."""
    return _RECORD.pack(len(ciphertext)) + ciphertext


def parse_header(data: bytes) -> Header:
    """Parse and validate the header at the start of ``data``."""
    if len(data) < HEADER_FIXED_SIZE:
        msg = f"file is too small to contain a log header ({len(data)} bytes)"
        raise LogFormatError(msg)

    magic, version, key_algorithm, cipher, reserved, iv, wrapped_length = _HEADER.unpack_from(data, 0)
    if magic != MAGIC:
        msg = "missing LGC1 header (legacy or non-encrypted log)"
        raise LogFormatError(msg)
    if version != VERSION:
        msg = f"unsupported log header version {version}"
        raise LogFormatError(msg)
    if key_algorithm != KEY_ALGORITHM_RSA_OAEP_SHA256:
        msg = f"unsupported key algorithm {key_algorithm}"
        raise LogFormatError(msg)
    if cipher != CIPHER_AES_256_CBC:
        msg = f"unsupported cipher {cipher}"
        raise LogFormatError(msg)
    if reserved != 0:
        msg = f"unsupported header flags {reserved}"
        raise LogFormatError(msg)

    body_offset = HEADER_FIXED_SIZE + wrapped_length
    if len(data) < body_offset:
        msg = "truncated log header: wrapped key is incomplete"
        raise LogFormatError(msg)

    return Header(
        iv=iv,
        wrapped_key=data[HEADER_FIXED_SIZE:body_offset],
        body_offset=body_offset,
    )


def iter_records(data: bytes, offset: int) -> Iterator[Record]:
    """Yield framed records starting at ``offset``."""
    while offset < len(data):
        if len(data) - offset < RECORD_PREFIX_SIZE:
            msg = f"truncated record header at offset {offset}"
            raise LogFormatError(msg)

        (length,) = _RECORD.unpack_from(data, offset)
        offset += RECORD_PREFIX_SIZE

        if length == 0 or length % BLOCK_SIZE != 0:
            msg = f"record at offset {offset - RECORD_PREFIX_SIZE} has invalid length {length}"
            raise LogFormatError(msg)

        end = offset + length
        if end > len(data):
            msg = f"truncated record body at offset {offset} (need {length} bytes, have {len(data) - offset})"
            raise LogFormatError(msg)

        yield Record(ciphertext=data[offset:end])
        offset = end
