# TLS 1.3 cryptographic components

AETHER contains a freestanding TLS 1.3 client and its cryptographic components.
The browser can retrieve HTTPS pages when an operator has provisioned a
supported trust bundle in AFS.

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
- The connected client processes bounded session tickets without retaining
  them, handles requested key updates and recognizes authenticated close
  notifications. The browser carries records over the IPv6 TCP service.
- Native RSA public signature verification for PKCS #1 v1.5 with SHA-256
  and RSA-PSS with SHA-256 and a 32-byte salt. Supported keys have exponent
  65537 and 2048, 3072 or 4096 bits.
- A restricted X.509 path verifier and ATB1 trust bundle reader. It checks
  ordered chains, signatures, validity, CA constraints, path lengths, key
  usage, server authentication EKU and DNS subject alternative names.
  It supports a complete leftmost wildcard matching one DNS label. It never
  falls back to the common name. A pinned self-signed root is required.

The key schedule accepts a shared secret and transcript hashes supplied by
its caller. The caller must hash complete handshake messages, including
their handshake headers and excluding record headers. Record contexts must
never be initialized twice for sending with the same traffic secret.
Generate ephemeral private keys using a cryptographic random source and
clear secrets when they are no longer needed.

## Remaining protocol work

The caller must supply a provisioned trust bundle, a current UTC value and
96 fresh random bytes per handshake. `CLOCK_UTC` uses the boot CMOS clock
and elapsed timer ticks, as described in [Clock](CLOCK.md). Its accuracy is
not authenticated. The clock and trust bundle must be managed by the system
operator.

The verifier accepts only RSA/SHA-256 certificate signatures and RSA public
keys in the profile above. It rejects unsupported critical extensions and
name or policy constraints. It has no revocation checks, cross-signing,
alternative path construction, IP identity matching or general PKIX policy
processing. It has not undergone independent security review. See the
[X.509 profile](https://www.rfc-editor.org/rfc/rfc5280.html),
[RSA specification](https://www.rfc-editor.org/rfc/rfc8017.html) and
[TLS service identity rules](https://www.rfc-editor.org/rfc/rfc9525.html).
The client supports a single cipher suite and key exchange. It does not
support HelloRetryRequest, PSK, early data, resumption or client certificates.
Only NewSessionTicket, KeyUpdate and close_notify are handled after the
handshake. Independent security review and timing analysis remain necessary
before use as a general-purpose secure browser.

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

`make x509-test` compares RSA verification against the host cryptography
library and exercises certificate paths, invalid signatures, time, DNS,
constraints, malformed bundles and trust selection. It requires the optional
`cryptography` package and a host C compiler.

`make tls-client-test` uses the host OpenSSL-backed Python TLS server and
the optional `cryptography` package. The test independently verifies a
generated CA and leaf certificate and the RSA-PSS handshake signature, then
checks them with the native verifier.
Tests cover a successful exchange, fragmented messages, wrong hostname,
rejected signature, altered records and independently encoded post-handshake
records. `make tls-client-qemu-test` replays
the authenticated exchange in a freestanding AEX under BIOS and UEFI with
one and four virtual CPUs. The AEX reads the test trust bundle from AFS,
obtains UTC from the kernel and verifies the chain and handshake signature
using the native code. Network traffic is replayed from the host exchange.

Both `x509-test` and `tls-client-test` are included in the host-side `make
test` target so certificate-path and handshake regressions are checked with
the rest of the native suite.

`make https-browser-qemu-test` boots the graphical browser with a temporary
test CA in AFS. An OpenSSL-backed peer exchanges live TLS records over the
isolated IPv6 fixture. The test checks the rendered page after authentication.
The temporary CA is removed with the test directory.

## Provisioning a trust bundle

Supply a PEM file of roots whose trust policy you have independently chosen.
The builder validates supported self-signed roots and prints their SHA-256
fingerprints. It requires a host C compiler.

```sh
python3 tools/build-trust-bundle.py approved-roots.pem tls-roots.atb
```

The optional `--skip-unsupported` flag omits unsupported roots and prints
their fingerprints. `--replace` permits replacement of an existing regular
output file. Review the accepted roots before installing the bundle as
`tls-roots.atb` in AFS. The file is a trust input and must be protected from
untrusted writers. No public root bundle is installed by default.

`aether_tls_trust_open` loads this file from AFS, obtains the current UTC
value from the kernel and initializes the store. Initialize the handle to
zero before opening it. Call `aether_tls_trust_close` after the connection
to release its mapping. The HTTPS transport opens this trust file for each
request, passes the store callbacks to the TLS client, and closes the mapping
when the request finishes. The browser shows a distinct error if the bundle
or clock is unavailable. No public root bundle is installed by default.

ATB1 starts with the four ASCII bytes `ATB1`, a big-endian 16-bit root count,
two zero bytes and a sequence of 24-bit big-endian lengths followed by DER
certificates. The reader limits bundles to 128 roots and 512 KiB. The selected
root is verified again when validating a chain. Bundle contents must remain
immutable for the lifetime of the store context.

## References

- [TLS 1.3 specification, RFC 9846](https://www.rfc-editor.org/rfc/rfc9846.html)
- [TLS 1.3 example traces, RFC 8448](https://www.rfc-editor.org/rfc/rfc8448.html)
- [HKDF, RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html)
- [ChaCha20-Poly1305, RFC 8439](https://www.rfc-editor.org/rfc/rfc8439.html)
- [X25519, RFC 7748](https://www.rfc-editor.org/rfc/rfc7748.html)
