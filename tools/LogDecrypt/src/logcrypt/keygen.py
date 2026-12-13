"""Generate the RSA key pair used for hybrid log encryption."""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path
from typing import Sequence

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa

_PRIVATE_NAME = "log_private.pem"
_PUBLIC_NAME = "log_public.pem"


def _write_private(path: Path, key: rsa.RSAPrivateKey) -> None:
    path.write_bytes(
        key.private_bytes(
            encoding=serialization.Encoding.PEM,
            format=serialization.PrivateFormat.PKCS8,
            encryption_algorithm=serialization.NoEncryption(),
        )
    )
    if os.name == "posix":
        path.chmod(0o600)


def _write_public(path: Path, key: rsa.RSAPrivateKey) -> None:
    path.write_bytes(
        key.public_key().public_bytes(
            encoding=serialization.Encoding.PEM,
            format=serialization.PublicFormat.SubjectPublicKeyInfo,
        )
    )


def _load_private(path: Path) -> rsa.RSAPrivateKey:
    key = serialization.load_pem_private_key(path.read_bytes(), password=None)
    if not isinstance(key, rsa.RSAPrivateKey):
        msg = f"{path} is not an RSA private key"
        raise ValueError(msg)
    return key


def _ensure_pair(out_dir: Path, private_path: Path, public_path: Path) -> int | None:
    """Keep an existing pair, or return None when a new pair must be generated."""
    has_private = private_path.exists()
    has_public = public_path.exists()
    if has_private and has_public:
        print(f"logcrypt-keygen: key pair already present in {out_dir}")
        return 0
    if has_private:
        try:
            key = _load_private(private_path)
        except (OSError, TypeError, ValueError) as error:
            print(f"logcrypt-keygen: {error}", file=sys.stderr)
            return 1
        _write_public(public_path, key)
        print(f"derived public key from existing private key: {public_path}")
        return 0
    if has_public:
        print(
            "logcrypt-keygen: private key is missing; generating a new pair "
            "(logs written with the previous public key can no longer be decrypted)",
            file=sys.stderr,
        )
    return None


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="logcrypt-keygen",
        description="Generate the RSA-3072 key pair used to wrap per-run AES log keys.",
    )
    parser.add_argument("--out-dir", type=Path, default=Path("keys"), help="directory for the generated PEM files")
    parser.add_argument(
        "--bits",
        type=int,
        default=3072,
        choices=(2048, 3072, 4096),
        help="RSA modulus size (default: 3072)",
    )
    parser.add_argument("--force", action="store_true", help="overwrite existing key files")
    parser.add_argument(
        "--ensure",
        action="store_true",
        help="create a missing private/public file while keeping a complete pair intact",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = _build_parser().parse_args(argv)

    private_path = args.out_dir / _PRIVATE_NAME
    public_path = args.out_dir / _PUBLIC_NAME

    if args.ensure and not args.force:
        result = _ensure_pair(args.out_dir, private_path, public_path)
        if result is not None:
            return result
    elif not args.force:
        existing = [path for path in (private_path, public_path) if path.exists()]
        if existing:
            names = ", ".join(str(path) for path in existing)
            print(f"logcrypt-keygen: refusing to overwrite {names} (use --force)", file=sys.stderr)
            return 1

    args.out_dir.mkdir(parents=True, exist_ok=True)
    key = rsa.generate_private_key(public_exponent=65537, key_size=args.bits)
    _write_private(private_path, key)
    _write_public(public_path, key)

    print(f"private key: {private_path}")
    print(f"public key:  {public_path}")
    print()
    print("Configure the writer with the public key path or its PEM contents, then decrypt with:")
    print(f"  logcrypt-decrypt --private-key {private_path} <log-file>")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
