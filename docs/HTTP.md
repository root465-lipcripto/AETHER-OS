# HTTP client

AETHER applications can issue a single HTTP/1.1 GET over the IPv6 TCP
service. The implementation is in [http.h](../userspace/http.h),
[http.c](../userspace/http.c) and [http_tcp.c](../userspace/http_tcp.c).
Link both C files into the AEX application. The TCP service handle must be
granted to the application in both IPC directions, and the calling task must
reserve its receive mailbox for this exchange.

## Request and response

Call `aether_http_get_ipv6` with the service handle, a resolved IPv6 address,
a local port, a remote port, the Host authority, and an origin-form target
such as `/index.html`. Include the port in the authority when appropriate.
The caller supplies the body buffer and its capacity. On success the response
contains the HTTP status and the number of decoded body bytes. HTTP error
status codes are returned as successful exchanges with their status intact.
The buffer can contain partial data on failure and must then be discarded.

The timeout covers connection setup, request transmission and response
reading in system ticks, at 100 ticks per second. Cleanup has a separate
bounded deadline. Busy connections are retried until the deadline. Choose
a fresh local port when a previous connection remains in TIME-WAIT.

The incremental parser handles fixed-length, chunked and close-delimited
responses, informational responses, and trailers. It exposes one bounded
`Location` value for redirect responses; duplicate or oversized `Location`
fields are rejected. This low-level client still performs exactly one GET and
does not follow redirects by itself. It rejects conflicting
lengths, simultaneous Transfer-Encoding and Content-Length, unsupported
transfer codings, malformed lines and truncated framed bodies. Header lines
are limited to 1024 bytes and the combined header and trailer sections to
8192 bytes. Body size is limited by the caller's buffer. The request builder
limits the complete request to 1024 bytes and rejects control characters.

## Verification and limits

`make http-test` exercises fragmented input, framing, bounds, `Location`
parsing and malformed responses on the host. `make http-qemu-test` runs an AEX client against an
independent IPv6 peer in BIOS and UEFI. It checks request bytes, out-of-order
response delivery, chunked and fixed bodies, invalid framing, size limits,
timeouts and a subsequent connection after cleanup.

The client accepts a resolved address. Applications can use the existing
AAAA resolver before calling it. Automatic redirects are implemented by the
graphical browser, with a five-hop limit; this low-level API does not follow
them. Proxies, authentication, other methods, decompression and connection
reuse are not implemented. Cleartext HTTP provides no confidentiality or
server authentication.
