# Networking

AETHER supports legacy and modern VirtIO-net PCI devices and a raw Ethernet interface for trusted AEX tasks. Modern RX uses MSI-X when available. Legacy and non-MSI-X devices use timed polling. TX remains synchronous. The interface uses one shared receive queue. `start-net FILE` grants the network right to a child from the initial shell. See [SYSCALL_ABI.md](SYSCALL_ABI.md) for limits and errors.

## Packet parsing

The Ethernet parser recognizes the 14-byte Ethernet II header. VLAN tags are not decoded. The IPv4 parser checks header length, total length, and header checksum, and exposes fragment metadata without reassembly. The IPv4 ARP codec validates Ethernet/IPv4 address resolution packets and builds requests and replies; ARP probes with sender address `0.0.0.0` are accepted as described in [RFC 5227](https://www.rfc-editor.org/rfc/rfc5227). The frame layout follows [RFC 826](https://www.rfc-editor.org/rfc/rfc826). The IPv4 UDP frame codec builds and validates unfragmented UDP over IPv4, including the optional IPv4 UDP checksum and Ethernet destination checks. Both codecs are integrated into the Ring 3 `ipv6-control` service: DHCPv4 and address-conflict detection use ARP, and the service exposes bounded IPv4 UDP endpoints after a lease is active. `make ipv4-udp-qemu-test` verifies DHCPv4, ARP neighbor resolution, and a bidirectional IPv4 UDP datagram under BIOS and UEFI QEMU.

The IPv6 parser follows the base header and structurally walks Hop-by-Hop Options, Destination Options, Routing, and Fragment headers in their wire order. It checks lengths, option boundaries, fragment alignment and size, and limits the chain to eight extension headers. It treats AH and ESP as opaque. It reports the upper layer as unavailable for incomplete fragments, routing headers with segments left, protected headers, and No Next Header. Ethernet padding beyond the IPv6 payload length is ignored. Jumbograms are unsupported.

Parsing does not process option actions, authenticate packets, perform routing, or validate transport headers. The `ipv6-control` service builds on it with Neighbor Discovery, router and prefix state, SLAAC, DHCPv6, neighbor resolution, DNS, UDP endpoints, and TCP streams. Fragment reassembly accepts non-overlapping pieces out of order, expires incomplete datagrams after 60 seconds, and drops overlapping pieces. It allows two concurrent datagrams, up to 64 pieces in each, and up to 2048 bytes of headers before the Fragment header. Mixed ECT(0)/ECT(1) pieces without CE are dropped. CE is retained when the fragments are ECN-capable; Not-ECT mixed with ECN-capable fragments is dropped. A caller must complete the relevant protocol processing before delivering a packet to a transport.

The wire format follows [RFC 8200](https://www.rfc-editor.org/rfc/rfc8200/) and the Hop-by-Hop processing considerations in [RFC 9673](https://www.rfc-editor.org/rfc/rfc9673/); ECN reassembly follows [RFC 3168](https://www.rfc-editor.org/rfc/rfc3168/). `make ipv6-reassembly-test` covers out-of-order and overlapping pieces, limits, expiry, atomic fragments, pre-fragment extensions and ECN combinations. `make udp-qemu-test` verifies out-of-order IPv6 fragments deliver a checked UDP datagram to a ring-3 endpoint under BIOS and UEFI. Host parser tests cover malformed lengths, extension limits, fragment fields and opaque headers.

## IPv4 DHCP client

The DHCPv4 client implements bounded BOOTP framing and the
Discover/Offer/Request/Ack address exchange, retransmission backoff, T1 renewal,
T2 rebinding and lease expiry. It validates the transaction ID, Ethernet
client identity, cookie, option lengths, server identifier, contiguous subnet
mask and ordered lease timers. Router and DNS parameters are retained when
present. `make dhcp4-test` covers these cases and malformed input. The
`ipv6-control` network service sends and receives DHCPv4 over the IPv4 UDP
codec and the raw VirtIO-net interface. After an ACK it runs three ARP address
probes, waits two seconds, and sends an ARP announcement before reporting the
lease ready. A detected conflict sends DHCPDECLINE and starts a new discovery
after a ten-second cooldown. `make dhcp4-qemu-test` scripts the
Discover/Offer/Request/Ack exchange and T1 renewal in BIOS and UEFI QEMU.
DHCP message behavior follows
[RFC 2131](https://www.rfc-editor.org/rfc/rfc2131).

`kernel/ipv4_route.c` has a host-tested route selector for local delivery,
on-link neighbors, an on-link DHCP gateway, and destinations without a route.
`kernel/ipv4_neighbor.c` adds a bounded eight-entry ARP neighbor cache with
validated learning, 30-second reachability aging, and three one-second probes
for pending resolutions. `ipv6-control` feeds validated ARP observations into
the cache after DAD. Ring 3 IPv4 UDP endpoints support bind, close, bounded FIFO
receive, local delivery, and sends up to 1232 bytes. Routed sends select an
on-link neighbor or DHCP gateway, start ARP resolution when needed, and retry
the staged send while the neighbor is pending. The Ring 3 helper yields between
retries and returns timeout after one second if resolution does not complete.
The IPC operations and big-endian layouts are defined in
`userspace/include/ipv4_udp_protocol.h`; the original IPC send supports 40-byte
payloads. Queued sockets use staged IPC (`BEGIN`, 61-byte `CHUNK`, `COMMIT`)
and 60-byte receive reads for payloads up to 1232 bytes. The service currently
reserves four IPv4 endpoint slots with one queued datagram per endpoint to fit
the AEX memory limit. `userspace/udp4_socket.h` exposes
bind, send, receive and close helpers for Ring 3 applications. QEMU end-to-end
coverage for the IPv4 endpoint is scripted by `make ipv4-udp-qemu-test`; it
checks DHCP lease renewal, on-link ARP resolution and a bidirectional 1232-byte
UDP datagram under BIOS and UEFI. Both the DHCPv4 and IPv4 UDP QEMU targets passed
with QEMU 11.1.4 and its EPYC-v4 CPU profile. The DHCPv4 peer injects a valid
ARP claim during address probing, verifies DHCPDECLINE and reacquisition with a
new address, then withholds T1 and checks broadcast T2 Rebind without a Server
Identifier before ACKing from a second server. QEMU protocol coverage does not
establish compatibility with a physical NIC.

## IPv6 control service

The `ipv6-control` AEX service handles Neighbor Discovery, router advertisements and solicitation, SLAAC address lifetimes, DHCPv6, neighbor resolution, DNS, UDP endpoints, and TCP streams. Its ICMPv6 handling validates checksums, destinations, hop limits for Neighbor Discovery, and option lengths. It derives link-local and per-prefix global addresses with RFC 7217 stable opaque identifiers from a persistent per-install secret and probes them with Duplicate Address Detection before use. Fragment reassembly is bounded and tested. A complete production Neighbor Discovery policy remains open. The service consumes the shared receive queue, so it must be the active network consumer.

Build the service with the shared packet code and place the AEX in an AFS volume alongside `init.aex`.

```sh
scripts/build-aex-c.sh userspace/ipv6_control_service.c build/ipv6-control.aex \
  ipv6-control kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c \
  kernel/ipv6_neighbor.c kernel/ipv6_router.c kernel/ipv6_slaac.c \
  kernel/ipv6_route.c kernel/ipv6_udp.c userspace/udp_endpoint.c
python3 tools/afs.py put build/your-volume.afs ipv6-control.aex build/ipv6-control.aex
```

Run `start-net ipv6-control.aex` in the shell with a supported VirtIO-net device attached. The service consumes the shared receive queue, so only one consumer should run at a time. Stop it with the shell's `stop N` command. The test harness creates its own disposable volume and starts the service automatically.

`make ipv6-control-test` exercises valid and malformed control packets on the host. `make virtio-net-test` checks the DAD probe, conflict rejection, Neighbor Advertisement, Echo Reply, and the all-nodes response using independently constructed packets and checksum verification on BIOS and UEFI. The control messages follow [RFC 4443](https://www.rfc-editor.org/rfc/rfc4443/) and [RFC 4861](https://www.rfc-editor.org/rfc/rfc4861/). Ethernet address mapping follows [RFC 2464](https://www.rfc-editor.org/rfc/rfc2464/).

## Neighbor resolution

The control service accepts requests from tasks with an IPC send grant to the
service. The parent must also grant the service permission to reply to each
client. [neighbor_init.c](../tests/neighbor_init.c) and
[neighbor_client.c](../tests/neighbor_client.c) demonstrate the grant and
bootstrap sequence. The byte layouts are defined in
[neighbor_protocol.h](../userspace/include/neighbor_protocol.h).

A request contains operation `AETHER_NEIGHBOR_RESOLVE` followed by the
16-byte IPv6 address in network order. The eight-byte response contains
`AETHER_NEIGHBOR_RESULT`, a status byte, and six MAC bytes. The MAC is
meaningful only for `AETHER_NEIGHBOR_OK`. Clients should verify the sender
handle and the response operation. Invalid targets, exhausted retries and
device errors have distinct status values.

The service currently resolves link-local unicast addresses only. It keeps
eight entries and sends at most three multicast solicitations, one per 100 ticks,
on a cache miss. A solicited
advertisement must match the pending target, local destination, hop limit,
checksum and target link-layer option. The service handles one outstanding
resolution at a time. An entry defaults to stale after 3,000 ticks until a
router advertises Reachable Time. The next use returns the cached MAC and
starts a 500-tick delay. If no confirmation arrives, the service sends up to
three unicast probes, 100 ticks apart by default, then removes the entry.
Valid advertisements and trusted upper-layer confirmations can restore
reachability. Changed bindings honor the Override flag.

For upper-layer confirmation, send the 23-byte
`AETHER_NEIGHBOR_CONFIRM` message with the IPv6 address and the six-byte MAC
actually used. The service accepts it only if the cached binding still matches.
Only report confirmation after receiving evidence of forward-path progress.
IPC grants should be restricted to trusted clients. Router discovery and
authentication of neighbors remain unimplemented. See
[RFC 4861 sections 7.2 and 7.3](https://www.rfc-editor.org/rfc/rfc4861#section-7.2).

Run `make ipv6-neighbor-test` for cache expiry and eviction tests and
`make neighbor-qemu-test` for BIOS and UEFI integration. The latter exercises
IPC grants, solicitation and advertisement, cache hits, invalid requests,
retry exhaustion, delayed unicast reachability probes and confirmation through
the QEMU socket backend. Host tests also cover probe exhaustion and binding
changes.

## Router discovery

After link-local DAD succeeds, the service sends Router Solicitations to
`ff02::2`, up to three times at four-second intervals while no default router
is known. It accepts Router Advertisements from link-local sources with hop
limit 255, valid ICMPv6 checksums and structurally valid options. It tracks
up to four default routers and eight prefixes, including independent on-link
and autonomous lifetimes. It records advertised MTU, hop limit, and timing
values. Nonzero Reachable Time and Retrans Timer values update the neighbor
cache and solicitation retries after conversion from milliseconds to 100 Hz
kernel ticks. Missing values keep the protocol defaults. Reachable Time is
sampled uniformly from 0.5 to 1.5 times its advertised base when the random
syscall is available. The sample is refreshed when the base changes or after
three hours. Without RDRAND, the service uses the base interval directly.
The Source Link-Layer Address option seeds a missing router entry as STALE;
changed router link-layer addresses replace the cached binding as STALE.
After validation, the service retains the Managed and Other Configuration
bits from each advertisement for DHCPv6 policy. Managed advertisements start a
stateful exchange; Other-only advertisements start an Information-request
exchange. Replies are matched to the transaction, DUID, server and IAID before
their address or resolver settings are applied.

The standalone bounded codec in `userspace/dhcp6.c` builds Solicit, Request and
Information-request messages with DUID-LL, IA_NA, elapsed time and DNS/search
option requests. Information-request also asks for refresh timing options. It
validates Advertise and Reply transaction IDs, client/server identities, IAID,
nested IAADDR lifetimes, DNS addresses and domain-search labels. Its wire
formats follow [RFC 9915](https://www.rfc-editor.org/rfc/rfc9915) and the DNS
options in [RFC 3646](https://www.rfc-editor.org/rfc/rfc3646). Run
`make dhcp6-test` for its host tests. The Ring 3 network service sends and
retries Solicit, Request and Information-request exchanges, runs DAD on an
IA_NA address before exposing it through router IPC, and merges DHCP DNS and
search options with RDNSS and DNSSL results. It schedules Renew at T1 and
Rebind at T2, updates the selected server after a successful Rebind, and
removes the DHCP address and configuration when the valid lifetime expires.
Zero T1/T2 values use bounded client-selected deadlines at half and four-fifths
of the valid lifetime. `make dhcp6-qemu-test` uses a controlled server peer to
exercise malformed live Advertise and Reply handling, DAD, DNS/search, Renew,
unanswered Renew, Rebind, and server change under BIOS and UEFI QEMU; host
tests cover lease expiry and restart.
`make dhcp6-dnsmasq-qemu-test` starts `dnsmasq` on a TAP interface inside an
unprivileged user/network namespace, injects a Managed Router Advertisement,
and verifies a real IA_NA lease, DAD, DNS/search configuration and a T1 Renew
recorded by the server under BIOS and UEFI QEMU. A guest IPC check confirms the
address remains preferred and its visible valid lifetime rises again after the
Renew Reply. `make dhcp6-rebind-qemu-test` drops the server replies after T1,
keeps the same `dnsmasq` process running until it records T2 Rebind, then allows
its Reply through and checks that the guest refreshes the address lifetime.
This validates same-server Renew and Rebind interoperability; changed-server
acceptance remains covered by the controlled peer test above, not by `dnsmasq`
server takeover. The Rebind case waits through `dnsmasq`'s default 105-second
T2 deadline. `make dhcp6-kea-qemu-test` runs the same IA_NA, DAD, DNS/search
and T1 renewal checks against Kea in the isolated TAP namespace under BIOS and
UEFI QEMU. Set `AETHER_KEA_DHCP6` to the Kea `kea-dhcp6` executable when it is
not on `PATH`; set `AETHER_KEA_LIBDIR` and `AETHER_KEA_LFC` when using an
extracted package tree. The test keeps Kea's lease database and runtime files
inside `build/`. These checks cover the tested `dnsmasq` and Kea builds;
physical NIC compatibility and other DHCPv6 servers remain unverified. A
protocol exchange through QEMU is not proof of physical NIC compatibility.

Trusted IPC clients can query a slot using the three-byte request in
[router_protocol.h](../userspace/include/router_protocol.h). The 32-byte
response contains status, flags, prefix length, address, remaining valid and
preferred lifetimes in seconds, and MTU. Integers are big endian. For a
default router, flags encode preference as signed -1, 0 or 1. For a prefix,
flags indicate on-link and autonomous eligibility. When both flags are set,
the valid lifetime returned is the autonomous lifetime. Empty slots return
`AETHER_ROUTER_EMPTY`. Slot numbers are not stable across expiry and reuse.

Autonomous /64 prefixes feed SLAAC as described below. Route selection is
described below. Router Advertisements are unauthenticated. The current
service accepts one interface and uses bounded tables, so additional routers
and prefixes may be ignored.

`make ipv6-router-test` covers parsing and expiry. The VirtIO QEMU tests
inject malformed and valid advertisements and verify solicitation framing.
`make neighbor-qemu-test` also queries the learned router and prefix through
IPC on BIOS and UEFI. The protocol follows
[RFC 4861](https://www.rfc-editor.org/rfc/rfc4861#section-6.3) and supplies
autonomous prefixes to the procedures in
[RFC 4862](https://www.rfc-editor.org/rfc/rfc4862#section-5.5.3).

## Stateless address autoconfiguration

The service forms an address from each autonomous /64 prefix and the interface
identifier used for its link-local address. It sends a DAD solicitation before
using the address. A detected conflict leaves the address in the duplicate
state. Successful addresses answer ICMPv6 echo and neighbor solicitations.
The service tracks up to eight addresses, with preferred, deprecated and
invalid transitions driven by advertised lifetimes.

Unauthenticated advertisements follow the two-hour valid-lifetime protection
in [RFC 4862 section 5.5.3](https://www.rfc-editor.org/rfc/rfc4862#section-5.5.3).
The preferred lifetime is updated independently. Query address slots using
`AETHER_ROUTER_KIND_ADDRESS`. The response flags contain an
`AETHER_ADDRESS_*` state and the lifetime fields contain remaining seconds.
Duplicate addresses are retained until their valid lifetime expires. RFC 8064
recommends stable opaque identifiers using RFC 7217 instead of embedding a
stable link-layer address.

`userspace/slaac_iid.c` now implements the RFC 7217 pseudorandom derivation
with HMAC-SHA-256. It length-prefixes the stable interface identifier and
optional network identifier, includes the /64 prefix and DAD counter, and
uses the low 64 bits of the result as opaque IID bits. `make slaac-iid-test`
checks a fixed vector, repeatability, input separation and invalid inputs.
The helper exposes the RFC's default three total DAD candidates and leaves
the counter unchanged when exhausted. The supervisor checks the root AFS file
`ipv6-iid.key` at startup. A zero-filled image placeholder is replaced once
using the kernel random syscall, written back to AFS and read back for
verification. A missing key is allowed when no managed service declares the
exact-file read capability; a malformed or unreadable key, or a failed
write/readback, stops supervisor startup. If randomness is unavailable,
startup stops when a managed service needs the key; otherwise unrelated
desktop services can start and the network service fails closed when it
encounters the zero placeholder. The network service receives only the
read capability. Isolated protocol fixtures use a deterministic test key so
they can derive expected frames. Link-local and per-prefix global
SLAAC addresses use the same derivation with separate prefixes. On a DAD
collision, the service advances that prefix's counter and tries another IID,
up to three total candidates. DHCPv6-owned addresses do not use this retry
path. The supervisor's exact-file AFS capability path and the network
service's key load pass in BIOS and UEFI QEMU fixtures.

`make ipv6-slaac-test` checks lifetime transitions, bounded duplicate retry
and the two-hour rule. `make slaac-iid-test` checks a fixed vector,
repeatability, input separation and invalid inputs. The QEMU network tests
verify stable link-local/global DAD, conflict retry, neighbor resolution,
global echo replies and address queries. Physical AMD networking remains
unverified. Full socket semantics remain open.

## Route and source selection

Send a 17-byte `AETHER_ROUTE_QUERY` containing the destination address to the
control service. The 34-byte `AETHER_ROUTE_RESULT` contains a status, selected
source and next hop. The layouts and status constants are in
[router_protocol.h](../userspace/include/router_protocol.h).

For a destination advertised with the on-link flag, the next hop is the
destination itself. Otherwise the service selects a live default router,
preferring the highest advertised preference. An autonomous prefix alone
does not establish on-link reachability. The source selector favors an exact
local address, then a preferred address, then the longest matching prefix.
Link-local destinations use the link-local source. Local and multicast
results have distinct statuses and do not require neighbor resolution.

For unicast next hops, use the neighbor resolution IPC request with the
returned next-hop address. The service accepts global targets only when an
unexpired on-link prefix covers them. The current source selector implements
a subset of [RFC 6724](https://www.rfc-editor.org/rfc/rfc6724), and the
on-link decision follows the prefix-list model in
[RFC 5942](https://www.rfc-editor.org/rfc/rfc5942). Policy labels, temporary
addresses, multiple interfaces and router reachability ranking remain open.

`make ipv6-route-test` checks route expiry, source preference, local and
multicast results, and the distinction between on-link and routed
destinations. The QEMU neighbor test queries routes and resolves a global
on-link neighbor over VirtIO-net.

## IPv6 UDP endpoints

The control service provides UDP endpoints to trusted IPC clients. The
constants are defined in [udp_protocol.h](../userspace/include/udp_protocol.h).
Each task may bind one nonzero port. Eight bindings are available. The service
requires an explicit IPC send grant to the client and reclaims dead owners
when binding a port. [neighbor_init.c](../tests/neighbor_init.c) demonstrates
the bootstrap.

### Small datagrams

The original `BIND` interface accepts `[op, port16]`. `SEND` accepts
`[op, destination16bytes, port16, payload]` with up to 40 payload bytes.
Incoming `DATAGRAM` messages contain the source address, source port,
destination port and payload. The service sends operation results and
datagrams asynchronously. A full IPC mailbox drops incoming datagrams.
`CLOSE` releases the binding. Verify the IPC sender before accepting replies.

### Queued datagrams

Use `BIND_QUEUED` for payloads up to 1232 bytes. All multibyte integers use
big-endian order. Each request receives a reply whose operation is the
request operation plus one. The first two reply bytes contain the operation
and status. The layouts below omit those common reply bytes.

| Request | Bytes after operation | Successful reply data |
| --- | --- | --- |
| `BIND_QUEUED` | port16 | none |
| `BEGIN` | destination address (16 bytes), port16, payload length16 | none |
| `CHUNK` | offset16, 1–61 payload bytes | none |
| `COMMIT` | none | none |
| `CANCEL` | none | none |
| `RECV` | none | source address (16 bytes), source port16, destination port16, length16 |
| `READ` | offset16 | offset16, up to 60 payload bytes |
| `RELEASE` | none | none |
| `CLOSE` | none | none |

Send chunks in order starting at offset zero. An incomplete commit leaves the
staging buffer available for completion. Cancel discards it. A staged send
expires after 30 seconds from `BEGIN`. A successful commit releases staging
and returns the routing or transmission result, which can take time while
neighbor resolution runs. Zero-length datagrams can be committed without
chunks. An application must start a new send after a failed transmission.

`RECV` returns `EMPTY` until a datagram arrives. It exposes metadata without
removing the datagram. Read any offset up to the reported length, then release
it. The service retains up to four datagrams per queued binding in arrival order
and drops new arrivals while the queue is full. Oversized incoming datagrams are also
dropped. Closing the binding discards its receive queue and transmit staging. The
[large client](../tests/udp_large_client.c) exercises the protocol and checks
payload integrity.

IPv6 UDP uses the IPv6 pseudo-header checksum and rejects zero or invalid
checksums. Routing selects the source and next hop, then resolves the neighbor
on a cache miss. The queued limit fits a 1280-byte IPv6 packet with the base
header and UDP header. The UDP parser accepts a UDP segment up to 1460 bytes
including its 8-byte header, while the queued endpoint caps application
payloads at 1232 bytes. Transport processing through extension headers,
multicast membership and full socket semantics remain open. IPv4 currently
provides DHCPv4, bounded Ring 3 UDP endpoints and DNS AAAA resolution through
the DHCPv4-provided server list. General IPv4 A-record resolution and
TCP/HTTP remain open.
`make ipv4-arp-test` checks ARP framing, sender-MAC consistency, request/reply
formats and zero-address probes.
`make ipv4-udp-test` checks codec framing and malformed inputs,
`make ipv4-udp-endpoint-test ipv4-udp-socket-test` check endpoint and client
queue behavior, and `make ipv4-udp-qemu-test` checks integrated DHCPv4, ARP
resolution and bidirectional UDP under BIOS and UEFI. The IPv4 UDP integration
also checks an explicit DNS AAAA query and answer from an independent peer.
The frame codec can represent larger Ethernet payloads, but the queued
interface does not expose them.

Run `make ipv6-udp-test` for framing tests and `make udp-endpoint-test` for
ownership, staging, expiry and queue tests. `make udp-qemu-test` checks the
small interface on BIOS and UEFI. `make udp-large-qemu-test` checks 1232-byte
bidirectional transfers against an independently constructed peer, including
checksum rejection and invalid requests. See
[RFC 768](https://www.rfc-editor.org/rfc/rfc768) and
[RFC 8200 section 8.1](https://www.rfc-editor.org/rfc/rfc8200#section-8.1).

## DNS over IPv6 UDP

The [DNS library](../userspace/dns.h) builds recursive IN AAAA queries and
parses replies following [RFC 1035](https://www.rfc-editor.org/rfc/rfc1035)
and [RFC 3596](https://www.rfc-editor.org/rfc/rfc3596). It validates the
transaction ID and question, bounds name compression and CNAME traversal,
and returns up to four addresses with the minimum TTL of the selected chain.
It reports truncation, name errors, server errors and missing data separately.

The [UDP resolver](../userspace/dns_udp.c) uses a temporary queued binding
and checks the response source address and port. It ignores mismatched or
malformed responses until the supplied timeout expires. The caller supplies
the service handle, IPv6 server, unused local port, transaction ID and timeout
in clock ticks for the explicit API. The binding is closed on completion and
failure. Applications should use `aether_dns_resolve_aaaa_system` for
system-selected ports and IDs, with RDNSS discovery and DNSSL search.
The [client test](../tests/dns_client.c) exercises both APIs.

The system helper samples a 16-bit transaction ID and a port in
49152–65535, and retries up to eight bindings on collision. A search or
server failover may reuse the selected pair. It reports
`AETHER_DNS_NO_ENTROPY` when the random syscall fails and
`AETHER_DNS_BUSY` when all binding attempts collide. Queries advertise an
EDNS(0) UDP payload size of 1232 bytes. The parser accepts at most one OPT
record in the additional section, validates its owner, version and option
lengths, and accepts replies from servers that omit OPT. TCP fallback omits
OPT because the advertised size applies to UDP. Host tests cover valid and
malformed OPT records; `make dns-qemu-test` verifies EDNS queries and TCP
fallback against an independent peer in BIOS and UEFI.
DNSSEC validation remains open. DNS over IPv4 has an AAAA UDP resolver in
[`dns_udp4.c`](../userspace/dns_udp4.c) using the IPv4 endpoint service. The
system resolver tries validated RDNSS entries first, then DHCPv4 option 6
servers, and selects a random transaction ID and source port. It checks the
response source, port, transaction and question, and closes each binding on
completion. IPv4 DNS has no TCP fallback.
The explicit UDP APIs report a truncated reply to the caller.

The [TCP fallback](../userspace/dns_tcp.c) retries a validated UDP response
with the TC flag over TCP. The automatic, search, system and cached helpers
use this fallback. `aether_dns_resolve_aaaa_with_tcp` exposes it for an
explicit server and port. The timeout applies separately to UDP and TCP.
TCP uses the two-byte network-order length field and accepts messages up to
65,535 bytes. The resolver validates the transaction and question using the
same parser as UDP. See [RFC 7766](https://datatracker.ietf.org/doc/html/rfc7766).

The TCP resolver uses a 65,535-byte static workspace per AEX process and is
not reentrant within a process. Link `dns.c`, `dns_udp.c` and `dns_tcp.c`
with applications using the automatic resolver. The optional cache also
requires `dns_cache.c` and `dns_cache_udp.c`.

Run `make dns-test` for host tests and `make dns-qemu-test` for BIOS and UEFI
exchanges with an independent IPv6 peer. `make ipv4-udp-qemu-test` also
validates automatic selection of the DHCPv4 DNS server and a DNS-over-IPv4
AAAA round trip. The QEMU DNS test checks
a mismatched transaction, compressed CNAME and AAAA answers, port reuse, and
timeout.
It also exercises TCP fallback with a split length prefix, a response larger
than the UDP limit, a mismatched transaction and an invalid length.

## DNS cache

The optional [DNS cache](../userspace/dns_cache.h) holds up to eight positive
AAAA results per caller-owned cache. Entries are keyed by canonical DNS name
and IPv6 server address. The returned TTL is the remaining whole seconds,
measured against the 100 Hz system clock. Expired entries are discarded on
lookup or reused on insertion. Zero-TTL answers and negative responses are
never stored.

`aether_dns_resolve_aaaa_cached` uses an explicit server and selects a random
port and transaction ID on a miss. Initialize the cache with
`aether_dns_cache_init` before use. Callers must synchronize access if they
share a cache. The automatic RDNSS and search helpers remain uncached, so
applications can choose how to handle changing router advertisements.

Run `make dns-cache-test` for host checks. The BIOS and UEFI
`make dns-qemu-test` exchanges also verify that a repeated lookup with
different capitalization completes without a second DNS response.

## DNS configuration from router advertisements

The IPv6 control service accepts Recursive DNS Server options from validated
router advertisements, following [RFC 8106](https://datatracker.ietf.org/doc/html/rfc8106#section-5.1).
It keeps up to eight addresses in preference order. A new advertisement
refreshes an existing address, a zero lifetime removes it, and an infinite
lifetime remains valid until withdrawn. DNS lifetimes are independent of the
advertising router's default-route lifetime. Invalid RDNSS options are ignored.
When the list is full, the entry with the shortest remaining lifetime is evicted.

Query `AETHER_ROUTER_KIND_DNS` using the router IPC interface to retrieve
an address and its remaining lifetime. The
`aether_dns_resolve_aaaa_auto` helper queries this list and tries the next
server after a transport failure or timeout. The timeout is per server and
starts after the UDP send completes. A caller still supplies the local port
and transaction ID. The explicit-server API remains available.

`make ipv6-router-test` covers invalid options, ordering, refresh, withdrawal,
expiry, infinite lifetimes and capacity. `make dns-qemu-test` advertises two
servers in BIOS and UEFI QEMU, leaves the first silent and checks successful
resolution through the second. It also checks a mismatched reply and timeout.

DHCPv6 configuration, SEND authentication and multi-interface scope tracking remain open. Router advertisements are currently
unauthenticated. A host on the local link can advertise a false DNS server.

## DNS search suffixes

The control service also accepts DNSSL options from router advertisements
according to [RFC 8106 section 5.2](https://datatracker.ietf.org/doc/html/rfc8106#section-5.2).
It retains up to six suffixes with independent lifetimes. Advertisements
refresh entries, zero lifetime withdraws them, and expired entries are removed.
The parser accepts uncompressed DNS names using the ASCII letters, digits,
hyphens and underscores supported by the resolver. Malformed options are
discarded without changing the stored list.

Use `AETHER_ROUTER_KIND_SEARCH` to query an entry. The router result contains
the text length in `prefix_length`, the remaining lifetime in
`valid_seconds`, and a four-byte big-endian generation number at the start
of `address`. `AETHER_SEARCH_READ` accepts the index, a two-byte offset and
that generation number after the operation byte. Its reply contains the
operation, status, offset and up to 60 text bytes. A changed generation
invalidates the read so clients can avoid combining different advertisements.

`aether_dns_resolve_aaaa_search` expands single-label names using the
advertised suffixes in order. It proceeds to the next suffix after a negative
DNS answer and finally tries the bare name. Names containing a dot are queried
as supplied. Each candidate uses the automatic RDNSS server selection.
The QEMU DNS test checks short-name expansion, multi-chunk suffix reads and
rejection of an incorrect generation number.

## TCP over IPv6

The IPv6 control service also owns a bounded TCP transport. It shares the
network receive queue and neighbor cache with UDP. The service supports four
connections or listeners, one per task, with an 8192-byte send buffer and a
2048-byte receive buffer per connection. A listener accepts one connection
on its bound port. The application can release it and create another listener.

The stream state machine handles active, passive and simultaneous-open
handshakes, sequence number wraparound, bounded out-of-order reassembly,
partial acknowledgements, receive-window
updates, zero-window probes, retransmission with exponential backoff, and
orderly close. The retransmission timer uses measured round-trip times when
a segment has not been retransmitted. FIN-WAIT-2 expires after 60 seconds,
and TIME-WAIT retains the port for 120 seconds. See
[RFC 9293](https://datatracker.ietf.org/doc/html/rfc9293) and
[RFC 6298](https://datatracker.ietf.org/doc/html/rfc6298).

The IPC layouts are defined in [tcp_protocol.h](../userspace/include/tcp_protocol.h).
All multibyte values are big endian. Replies start with the result operation
and status. Verify the IPC sender before using a reply.

| Request | Bytes after operation | Successful reply data |
| --- | --- | --- |
| `OPEN` | local port16, remote IPv6 address, remote port16 | none |
| `LISTEN_REQUEST` | local port16 | none |
| `STATUS` | none | state8, readable16, writable16 |
| `WRITE` | 1–63 data bytes | accepted length16 |
| `READ` | none | up to 62 data bytes |
| `CLOSE` | none | none |
| `RELEASE` | none | none |
| `ABORT` | none | none |

State values are in [tcp_stream.h](../userspace/tcp_stream.h). Writes append
to the bounded send queue and return busy when it is full. Reads return empty when
there is no data yet and EOF after the peer closes its sending side.
`CLOSE` requests a graceful close after queued data is acknowledged.
`RELEASE` accepts closed, failed, TIME-WAIT or closing connections. Closing
connections continue in the service after release, with a 60-second limit.
Released TIME-WAIT connections move to a separate table of 32 entries and
retain their ports for 120 seconds. Duplicate FINs are acknowledged and
restart the timer. If the table is full, the connection retains its stream
slot until space becomes available or the timer expires.
`ABORT` immediately frees the local slot without sending a reset.

Build the service with `make network-service` to produce
`build/ipv6-control.aex`. The network test harness installs it in its
temporary AFS image and starts it with the network right. Applications need
the same IPC grants used by the existing network clients.
[The TCP client](../tests/tcp_client.c) demonstrates the request sequence.

The receiver stores up to 2048 bytes within the advertised window, using a
bitmap to track gaps. Overlapping retransmissions preserve the first accepted
bytes. A FIN received ahead of a gap is applied when preceding bytes arrive.
The sender tracks up to eight outstanding data segments. It uses slow start,
congestion avoidance, duplicate-ACK fast retransmission, recovery after
partial ACKs, and a reduced window after retransmission timeout. The
congestion window is bounded by the send buffer and is reduced after an idle
period. Zero-window probes use one byte of data and a bounded exponential
interval while the peer keeps its window closed. See
[RFC 5681](https://datatracker.ietf.org/doc/html/rfc5681),
[RFC 6582](https://datatracker.ietf.org/doc/html/rfc6582) and
[RFC 6298](https://datatracker.ietf.org/doc/html/rfc6298).

ICMPv6 Packet Too Big errors are accepted only when the checksum, local
destination, quoted IPv6/TCP tuple and quoted sequence range match an
outstanding connection. The service keeps up to eight per-destination PMTU
entries for ten minutes, applies the IPv6 1280-byte minimum, and resegments
outstanding TCP data promptly after a reduction. UDP currently stays within
the IPv6 minimum MTU. `make tcp-pmtu-qemu-test` injects a checksummed PTB with
the captured IPv6/TCP quote and verifies the data is resegmented and reassembled
under BIOS and UEFI. Parser and stream behavior also have host coverage.

SYN and SYN-ACK advertise SACK permission. When the peer also advertises
support, the receiver reports up to four ranges of buffered out-of-order
data, with the most recently received range first. The sender records
selectively acknowledged bytes until a cumulative ACK releases them.
During fast recovery it can retransmit a later hole while skipping
acknowledged ranges. A retransmission timeout clears this record so that
data discarded by the receiver can be sent again. The service selects a local
IPv6 MTU from 1280 through 1500 bytes, defaulting to 1500 before Router
Advertisement configuration. TCP advertises `MTU - 60` as its local MSS,
capped at 1440 bytes; data segmentation reserves room for negotiated SACK and
timestamp options so packets stay within that MTU. A path MTU learned from
validated ICMPv6 Packet Too Big messages is cached in a bounded per-destination
table for ten minutes; a lower PMTU updates active TCP streams and triggers
prompt resegmentation. See
[RFC 2018](https://datatracker.ietf.org/doc/html/rfc2018) and
[RFC 6675](https://datatracker.ietf.org/doc/html/rfc6675). Loss detection
uses a bounded byte scoreboard and the RFC 6675 loss threshold: more than
`(DupThresh - 1) * SMSS` selectively acknowledged bytes or three discontiguous
SACK ranges above a hole. SACK evidence can declare the first hole lost before
three duplicate ACKs arrive. When SACK was negotiated, the receiver also emits
one RFC 2883 DSACK range for the first duplicate run in the segment being
acknowledged. This covers duplicate bytes below the cumulative ACK and
overlaps with queued out-of-order data; for the latter, the containing receive
range follows as a regular SACK block. Host tests cover both forms, including
sequence wraparound. The independent BIOS/UEFI QEMU peer checks both forms:
a duplicate out-of-order byte appears as the first SACK block, followed by its
containing receive range; bytes already covered by the cumulative ACK appear
as a single DSACK block. Recovery now computes RFC 6675 `pipe` from unsacked
octets, `IsLost`, and `HighRxt`, and uses that estimate when accounting
retransmissions and allowing new data. `NextSeg` selects proven lost ranges,
then available new data, then fallback holes, with one rescue retransmission
when recovery would otherwise stall. Limited Transmit sends at most one MSS
of previously unsent data on each of the first two duplicate ACKs, bounded by
the receiver window and `cwnd + 2 MSS`, without changing `cwnd`. With SACK,
the ACK must add new SACK information. Those bytes are excluded from the
fast-recovery `ssthresh` calculation. Host tests cover the two sends, their
window bound, queued duplicate ACKs, SACK gating, and partial ACK accounting.
The independent BIOS/UEFI QEMU peer verifies both Limited Transmit sends,
third-duplicate-ACK retransmission, RTO retransmission of the same missing
range, suppression after fresh SACK information below the retained recovery
point, and release when cumulative ACK reaches the boundary. Host tests also
cover that RecoveryPoint behavior. See
[RFC 3042](https://www.rfc-editor.org/rfc/rfc3042.html) for Limited Transmit
and [RFC 5681](https://www.rfc-editor.org/rfc/rfc5681.html) for its duplicate
ACK and congestion-control requirements.

The handshake also offers the [RFC 7323](https://datatracker.ietf.org/doc/html/rfc7323)
Window Scale option. The local shift is zero because the receive buffer is
2048 bytes. When both peers offer scaling, subsequent incoming window fields
are shifted by the peer's negotiated value, limited to 14. SYN and SYN-ACK
window fields remain unscaled. A passive connection offers the option only
when the initial SYN contained it.

TCP also negotiates Timestamps as described in RFC 7323. The local clock
advances every 10 ms and uses a per-connection offset. Negotiated connections
echo the timestamp of the segment covering the last acknowledged sequence
and use valid echoes for RTT estimation. PAWS rejects older timestamps on
arrival, including on out-of-order data, and invalidates the saved timestamp
after 24 days without an update. Segments without a negotiated timestamp
are discarded, except for RST processing. With timestamps enabled, at most
three SACK ranges fit in the TCP option space. TIME-WAIT entries retain the
timestamp state needed to acknowledge duplicate FINs.

TCP negotiates classic Explicit Congestion Notification (ECN) during the
three-way handshake. It marks data packets ECT(0), echoes a received IPv6 CE
mark with ECE, reduces the congestion window on ECE, and sets CWR on the next
data packet. It does not mark pure ACKs or handshake packets ECN-capable.
The behavior follows the TCP mechanism in
[RFC 3168](https://www.rfc-editor.org/rfc/rfc3168); newer ECN extensions and a
full conformance suite remain open. IPv6 fragment reassembly runs before TCP.
Path-MTU feedback is covered by host parser/stream tests and the BIOS/UEFI
`tcp-pmtu-qemu-test`; broader router interoperability remains open. Following
[RFC 9293 section 3.8.5](https://datatracker.ietf.org/doc/html/rfc9293#section-3.8.5),
the receive path parses URG pointers, tracks the sequence-space boundary across
out-of-order data, and exposes the `AETHER_TCP_URGENT` query to report its
offset from the first unread byte. Its five-byte result contains operation,
status, pending flag and big-endian 16-bit offset; the offset can point ahead
of contiguous buffered data but stays inside the bounded receive window.
Applications can poll this boundary as they consume data. When the marker
arrives, advances, or is consumed, the service also sends an unsolicited
four-byte IPC event `[AETHER_TCP_URGENT_EVENT, pending, offset_be16]`; clients
must accept this event between ordinary replies. `pending=0` reports that the
application read past the marker. `AETHER_TCP_WRITE_URGENT` appends urgent bytes
and marks the end of the accepted data; the stream adjusts the pointer for
each segment and retransmission, then clears it when acknowledged. Urgent data
is still exposed in the normal ordered byte stream, so this is not a separate
out-of-band receive channel.
An unmatched tuple now receives a sequence-correct stateless RST unless the
incoming segment is itself a reset. The service generates initial sequence
numbers internally and returns `AETHER_TCP_NO_ENTROPY` if its key cannot be
initialized. The implementation remains an early bounded transport.

TCP IPC preserves fixed response sizes when a connection slot is already gone:
status replies are seven bytes, urgent-status replies five, and write results
four with `AETHER_TCP_NO_STREAM` and zero accepted bytes. Malformed write
lengths also retain the four-byte result shape and report `AETHER_TCP_INVALID`.
`make tcp-service-test` covers the missing-stream replies. `make ipv6-tcp-test`
checks framing and checksums. `make tcp-stream-test` checks state transitions, sequence
wraparound, partial ACKs, zero windows, timeouts, simultaneous open and close.
`make tcp-qemu-test` exercises active,
passive and simultaneous-open connections with an independent IPv6 peer on
BIOS and UEFI, including a retransmission after a deliberately withheld ACK.
The bulk-transfer test drops a segment and checks retransmission after three
duplicate ACKs.
It also negotiates SACK and ECN, injects a CE-marked data segment, checks the
receiver's ECE response, observes CWR on the next data packet, checks the
receiver's gap report and sends selective acknowledgements during bulk loss
recovery. The independent peer also verifies the ACK and non-ACK stateless RST
sequence rules, payload/SYN/FIN sequence-space accounting, and reset-loop
suppression for segments sent to closed tuples under both firmware paths. Its
urgent-data exchange checks that the application receives an asynchronous
marker event three bytes past the first unread byte after out-of-order data is
assembled and an inactive event after the application reads past the boundary.
Host tests also
check offset movement as the read cursor advances, urgent send offsets across
MSS segmentation, retransmission and acknowledgement. The passive QEMU exchange
checks the outgoing URG flag and pointer from the independent peer.

## System randomness

The kernel exposes `AETHER_SYS_RANDOM` for up to 64 bytes per call.
The arguments are a writable user buffer and its length. A zero-length
request succeeds without accessing the buffer. Oversized requests return
`-AETHER_E2BIG`, invalid buffers return `-AETHER_EFAULT`, missing RDRAND
returns `-AETHER_ENODEV`, and exhaustion of bounded hardware retries
returns `-AETHER_EAGAIN`. Failed calls leave the user buffer unchanged.

The kernel checks the x86 CPUID RDRAND bit before executing the instruction
and makes at most ten attempts per 64-bit word. This implementation trusts
the CPU or hypervisor to provide suitable random values. It has no software
entropy pool, independent health testing or fallback source.

The TCP service obtains a 128-bit key on first use and combines a
SipHash-2-4 hash of the connection tuple with a clock component and a
counter. Passive connections use the same policy when the SYN arrives.
See [RFC 9293](https://datatracker.ietf.org/doc/html/rfc9293) for initial
sequence number considerations and [RFC 5452](https://datatracker.ietf.org/doc/html/rfc5452)
for DNS response matching and source-port randomization.

Run `make random-test siphash-test` for host checks and
`make random-qemu-test` for BIOS and UEFI checks with RDRAND enabled and
disabled. The SipHash tests use reference vectors. Physical AMD hardware
and the quality of the hardware random source remain unverified.

## VirtIO PCI interfaces

See [VirtIO PCI transport](VIRTIO_PCI.md) for feature negotiation, MMIO mapping and tests of the legacy, transitional and modern network paths.
