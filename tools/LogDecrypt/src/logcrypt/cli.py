"""Single entry point: ``logcrypt <keygen|decrypt> ...``."""

from __future__ import annotations

import sys
from typing import Sequence

from . import decrypt, embed, keygen

_COMMANDS = {
    "keygen": (keygen.main, "generate the RSA key pair used for log encryption"),
    "decrypt": (decrypt.main, "decrypt a log file with the RSA private key"),
    "embed": (embed.main, "embed the RSA public key into a C++ header"),
}


def main(argv: Sequence[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if not args or args[0] in {"-h", "--help"}:
        print("usage: logcrypt <command> [options]")
        print()
        for name, (_, summary) in _COMMANDS.items():
            print(f"  {name:<8} {summary}")
        print()
        print("Run 'logcrypt <command> --help' for command options.")
        return 0 if args else 2

    command, rest = args[0], args[1:]
    handler = _COMMANDS.get(command)
    if handler is None:
        print(f"logcrypt: unknown command '{command}'", file=sys.stderr)
        return 2
    return handler[0](rest)


if __name__ == "__main__":
    raise SystemExit(main())
