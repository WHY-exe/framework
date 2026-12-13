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
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = _build_parser().parse_args(argv)

    private_path = args.out_dir / _PRIVATE_NAME
    public_path = args.out_dir / _PUBLIC_NAME
    existing = [path for path in (private_path, public_path) if path.exists()]
    if existing and not args.force:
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
