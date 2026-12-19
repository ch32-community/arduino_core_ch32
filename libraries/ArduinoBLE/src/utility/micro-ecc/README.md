# micro-ecc

[micro-ecc](https://github.com/kmackay/micro-ecc) v1.1 (tag `v1.1`) by Kenneth
MacKay, BSD 2-clause license (LICENSE.txt). ArduinoBLE uses it for the P-256
key exchange of LE Secure Connections (`../../BLESecureConnections.cpp`).

Only the files `uECC.c` needs: `uECC.c`, `uECC.h`, `uECC_vli.h`, `types.h`,
`platform-specific.inc`, `curve-specific.inc` (no assembly: none for RISC-V).

One change: in `uECC.h`, the curves other than secp256r1 and the compressed
point format are switched off (marked "ArduinoBLE").
