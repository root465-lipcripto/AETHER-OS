# TLS 1.3 cryptographic components

AETHER contains a freestanding TLS 1.3 client and its cryptographic components.
The browser still supports plain HTTP only.

## Implemented components

- Streaming SHA-256, HMAC-SHA-256 and HKDF-SHA-256.
- X25519 public-key and shared-secret operations. The shared-secret API
  rejects an all-zero result.
- TLS 1.3 SHA-256 key derivation for a full handshake without a PSK,
  application traffic secrets, Finished verification, traffic key and IV
  derivation, and traffic-secret updates.
- ChaCha20-Poly1305 authenticated encryption and decryption. Decryption
  verifies the tag before writing plaintext.
- TLS 1.3 encrypted record encoding and decoding with ChaCha20-Poly1305,
  optional zero padding, bounded record sizes and separate sequence numbers
  per direction. Invalid incoming records disable the receive context.
- A bounded client handshake using X25519, ChaCha20-Poly1305 and SHA-256.
  It reassembles fragmented handshake messages, checks the server Finished,
  sends the client Finished and exchanges application records. The client
  requires caller-provided certificate-chain and RSA-PSS signature verification
  callbacks. Authentication failure clears the client state.

The key schedule accepts a shared secret and transcript hashes supplied by
its caller. The caller must hash complete handshake messages, including
their handshake headers and excluding record headers. Record contexts must
never be initialized twice for sending with the same traffic secret.
Generate ephemeral private keys using a cryptographic random source and
clear secrets when they are no longer needed.

## Remaining protocol work

The system has no native certificate-chain or hostname validator, RSA-PSS
verifier, trust store, or reliable certificate validity clock yet. The caller
must provide all of these checks and 96 fresh random bytes per handshake.
The client supports a single cipher suite and key exchange. It does not
support HelloRetryRequest, PSK, early data, resumption, client certificates,
post-handshake messages or alerts. The browser has no TLS transport integration.
Do not enable HTTPS until the authentication and transport work is complete.
Independent security review and timing analysis remain necessary.

## Verification

`make crypto-test` runs published SHA-256, HMAC, HKDF, X25519,
ChaCha20-Poly1305 and TLS 1.3 key-schedule vectors. It also compares the
implementation with Python's hash and HMAC functions. When the optional
`cryptography` package is installed, additional randomized X25519, AEAD and
record comparisons run against its independent implementation.

`make crypto-qemu-test` builds a freestanding AEX test and runs the vectors
under BIOS and UEFI with one and four virtual CPUs. These tests establish
functional results for the covered cases. They do not establish resistance
to timing attacks or replace an independent cryptographic audit.

`make tls-client-test` uses the host OpenSSL-backed Python TLS server and
the optional `cryptography` package. Test callbacks independently verify a
generated CA and leaf certificate and the RSA-PSS handshake signature.
Tests cover a successful exchange, fragmented messages, wrong hostname,
rejected signature and altered records. `make tls-client-qemu-test` replays
the authenticated exchange in a freestanding AEX under BIOS and UEFI with
one and four virtual CPUs. The QEMU fixture uses pinned test hashes for its
authentication callbacks. It does not validate certificates inside AETHER.

## References

- [TLS 1.3 specification, RFC 9846](https://www.rfc-editor.org/rfc/rfc9846.html)
- [TLS 1.3 example traces, RFC 8448](https://www.rfc-editor.org/rfc/rfc8448.html)
- [HKDF, RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html)
- [ChaCha20-Poly1305, RFC 8439](https://www.rfc-editor.org/rfc/rfc8439.html)
- [X25519, RFC 7748](https://www.rfc-editor.org/rfc/rfc7748.html)
