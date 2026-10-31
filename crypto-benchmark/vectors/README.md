# Official protocol fixtures

Downloaded 2026-10-30. The exact files are checked in for reproducibility.

- [nip44.vectors.json](https://github.com/paulmillr/nip44/blob/main/nip44.vectors.json), SHA-256 `269ed0f69e4c192512cc779e78c555090cebc7c785b609e338a62afc3ce25040`.
- [bip340.csv](https://github.com/bitcoin/bips/blob/master/bip-0340/test-vectors.csv), SHA-256 `34c9d1d9c3a88d524bc80778540dc43f8306ec249a7485293063c376db851c2d`.

Run `python3 crypto-benchmark/scripts/generate_vectors.py` to regenerate `generated.h`.
The firmware checks all published conversation/message-key, padding, short/long encryption/decryption, invalid-key/decryption fixtures, and BIP-340 verification vectors; the four 32-byte BIP-340 signing fixtures also match exactly.
