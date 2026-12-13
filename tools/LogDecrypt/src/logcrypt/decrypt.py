"""Decrypt logs written by FileSinkEx and RotationFileSinkEx."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path
from typing import Sequence

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.padding import PKCS7

from .format import AES_KEY_SIZE, LogFormatError, iter_records, parse_header

_NAME_RE = re.compile(
    r"^(?P<prefix>.+?)\.(?P<run>\d{8}-\d{6}-\d{3}(?:-\d+)?)(?:\.(?P<index>\d+))?(?P<ext>\.[^.]+)?$"
)


class DecryptError(Exception):
    """Raised when a log cannot be decrypted."""


def load_private_key(path: Path) -> rsa.RSAPrivateKey:
    """Load an unencrypted PKCS#8/PKCS#1 RSA private key in PEM form."""
    data = path.read_bytes()
    key = serialization.load_pem_private_key(data, password=None)
    if not isinstance(key, rsa.RSAPrivateKey):
        msg = f"{path} is not an RSA private key"
        raise DecryptError(msg)
    return key


def unwrap_aes_key(private_key: rsa.RSAPrivateKey, wrapped_key: bytes) -> bytes:
    """Recover the AES key from its RSA-OAEP-SHA256 ciphertext."""
    try:
        key = private_key.decrypt(
            wrapped_key,
            padding.OAEP(mgf=padding.MGF1(hashes.SHA256()), algorithm=hashes.SHA256(), label=None),
        )
    except ValueError as error:
        msg = "failed to unwrap the AES key; the private key does not match this log"
        raise DecryptError(msg) from error
    if len(key) != AES_KEY_SIZE:
        msg = f"unwrapped AES key has {len(key)} bytes, expected {AES_KEY_SIZE}"
        raise DecryptError(msg)
    return key


def decrypt_part(path: Path, private_key: rsa.RSAPrivateKey, key_cache: dict[bytes, bytes]) -> bytes:
    """Decrypt every record of one log file, including its header."""
    data = path.read_bytes()
    header = parse_header(data)

    key = key_cache.get(header.wrapped_key)
    if key is None:
        key = unwrap_aes_key(private_key, header.wrapped_key)
        key_cache[header.wrapped_key] = key

    plaintext = bytearray()
    for index, record in enumerate(iter_records(data, header.body_offset)):
        decryptor = Cipher(algorithms.AES(key), modes.CBC(header.iv)).decryptor()
        padded = decryptor.update(record.ciphertext) + decryptor.finalize()
        unpadder = PKCS7(algorithms.AES.block_size).unpadder()
        try:
            plaintext += unpadder.update(padded) + unpadder.finalize()
        except ValueError as error:
            msg = f"invalid PKCS#7 padding in {path.name} record {index}; wrong key or corrupted file"
            raise DecryptError(msg) from error
    return bytes(plaintext)


def discover_parts(path: Path) -> list[Path]:
    """Return this encrypted log family, oldest rotated file first."""
    match = _NAME_RE.match(path.name)
    if match is None:
        msg = f"unsupported log filename: {path.name} (expected base.<YYYYMMDD-HHMMSS-mmm>[.<index>].ext)"
        raise DecryptError(msg)

    prefix = re.escape(match.group("prefix"))
    run = re.escape(match.group("run"))
    ext = re.escape(match.group("ext") or "")
    pattern = re.compile(rf"^{prefix}\.{run}(?:\.(?P<index>\d+))?{ext}$")

    parts: list[tuple[int, Path]] = []
    for candidate in path.parent.iterdir():
        if not candidate.is_file():
            continue
        found = pattern.match(candidate.name)
        if found is None:
            continue
        parts.append((int(found.group("index") or 0), candidate))

    if not parts:
        msg = f"no encrypted log files found next to {path}"
        raise DecryptError(msg)

    parts.sort(key=lambda item: item[0], reverse=True)
    return [candidate for _, candidate in parts]


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="logcrypt decrypt",
        description="Decrypt FileSinkEx/RotationFileSinkEx logs using the RSA private key.",
    )
    parser.add_argument("path", type=Path, help="encrypted log file (rotated siblings are discovered automatically)")
    parser.add_argument("--private-key", required=True, type=Path, help="PEM RSA private key")
    parser.add_argument("-o", "--output", type=Path, help="write plaintext to this file instead of stdout")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = _build_parser().parse_args(argv)

    try:
        private_key = load_private_key(args.private_key)
        parts = discover_parts(args.path)
        key_cache: dict[bytes, bytes] = {}
        plaintext = b"".join(decrypt_part(part, private_key, key_cache) for part in parts)
    except (DecryptError, LogFormatError, OSError, ValueError) as error:
        print(f"logcrypt decrypt: {error}", file=sys.stderr)
        return 1

    if args.output:
        args.output.write_bytes(plaintext)
    else:
        sys.stdout.buffer.write(plaintext)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
