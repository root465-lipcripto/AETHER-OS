CRYPTO_SOURCES := userspace/sha256.c userspace/tls13_keys.c userspace/chacha20_poly1305.c userspace/tls13_record.c userspace/x25519.c
.PHONY: build network-service test qemu-test e820-test uefi-build uefi-test exception-test high-memory-test virtio-blk-test virtio-net-test afs-test aex-test net-packet-test ipv4-arp-test ipv4-acd-test ipv4-route-test ipv4-neighbor-test ipv4-udp-endpoint-test ipv4-udp-socket-test ipv4-udp-test ipv4-udp-qemu-test dhcp4-test ipv6-control-test ipv6-neighbor-test ipv6-router-test ipv6-slaac-test slaac-iid-test ipv6-route-test ipv6-udp-test ipv6-tcp-test ipv6-reassembly-test tcp-stream-test tcp-service-test udp-endpoint-test udp-qemu-test udp-large-qemu-test dns-test dns-cache-test dns-qemu-test tcp-qemu-test tcp-pmtu-qemu-test neighbor-qemu-test dhcp6-test dhcp6-qemu-test dhcp6-info-qemu-test dhcp6-dnsmasq-qemu-test dhcp6-rebind-qemu-test dhcp6-kea-qemu-test keyboard-hid-test random-test siphash-test random-qemu-test afs-mount-test user-session-test preemption-test blocking-input-test runtime-console-test uefi-compositor-service-test clean

build uefi-build secure-uefi-test secureboot-uefi-image firmware-secureboot-qemu-test: TMPDIR := $(CURDIR)/build/tmp
export TMPDIR

build uefi-build secure-uefi-test secureboot-uefi-image firmware-secureboot-qemu-test: | build/tmp

build/tmp:
	mkdir -p $@

build:
	./scripts/build.sh

network-service:
	./scripts/build-network-service.sh

.PHONY: browser
browser:
	./scripts/build-browser.sh

.PHONY: desktop-image
desktop-image: uefi-build
	python3 scripts/build-desktop-image.py --replace

.PHONY: desktop-image-qemu-test
.PHONY: virtio-pci-qemu-test
virtio-pci-qemu-test: uefi-build
	python3 scripts/test-virtio-pci-qemu.py

.PHONY: virtio-recovery-qemu-test
virtio-recovery-qemu-test:
	python3 scripts/test-virtio-recovery.py

.PHONY: virtio-msix-qemu-test
virtio-msix-qemu-test:
	python3 scripts/test-virtio-msix.py

.PHONY: virtio-prefetch-qemu-test
virtio-prefetch-qemu-test:
	python3 scripts/test-virtio-prefetch.py

.PHONY: storage-wait-qemu-test
storage-wait-qemu-test:
	python3 scripts/test-storage-wait.py

.PHONY: virtio-pci-net-qemu-test
virtio-pci-net-qemu-test:
	python3 scripts/test-virtio-net.py --interface legacy --http --firmware both
	python3 scripts/test-virtio-net.py --interface transitional --http --firmware both
	python3 scripts/test-virtio-net.py --interface modern --http --firmware both

desktop-image-qemu-test: desktop-image
	python3 scripts/test-desktop-image-qemu.py
	python3 scripts/test-desktop-image-qemu.py --power-command reboot

test: launcher-test arcade-test terminal-pipeline-test terminal-env-test terminal-script-test task-input-test terminal-test boot-state-test update-test build cpu-test acpi-test ioapic-test xhci-test keyboard-hid-test mouse-hid-test afs-test aex-test editor-test desktop-test html-test crypto-test slaac-iid-test x509-test tls-client-test service-config-test ipc-queue-test net-packet-test ipv4-arp-test ipv4-acd-test ipv4-route-test ipv4-neighbor-test ipv4-udp-endpoint-test ipv4-udp-socket-test ipv4-udp-test dhcp4-test ipv6-control-test ipv6-neighbor-test ipv6-router-test ipv6-slaac-test ipv6-route-test ipv6-udp-test ipv6-reassembly-test ipv6-tcp-test tcp-stream-test tcp-service-test udp-endpoint-test dhcp6-test dns-test dns-cache-test http-test random-test siphash-test rtc-test
	python3 scripts/check-bios-image.py
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/framebuffer.c kernel/compositor.c tests/test_framebuffer.c -o build/test-framebuffer
	./build/test-framebuffer
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/compositor.c tests/test_compositor.c -o build/test-compositor
	./build/test-compositor
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/memory.c tests/test_memory.c -o build/test-memory
	./build/test-memory

qemu-test: build
	./scripts/test-qemu.sh
	./scripts/test-e820-truncation.sh
	python3 ./scripts/test-bios-large-kernel.py

.PHONY: boot-failure-test
boot-failure-test: | build/tmp
	TMPDIR="$(CURDIR)/build/tmp" python3 ./scripts/test-boot-failures.py

e820-test:
	./scripts/test-e820-truncation.sh

uefi-build:
	./scripts/build-uefi.sh

uefi-test: uefi-build
	./scripts/test-uefi.sh

exception-test:
	./scripts/test-exceptions.sh

high-memory-test: build uefi-build
	./scripts/test-high-memory.sh

virtio-blk-test:
	./scripts/test-virtio-blk.sh

virtio-net-test:
	python3 ./scripts/test-virtio-net.py --firmware both

afs-test:
	python3 tests/test_afs.py
	python3 scripts/test-afs-metadata-cache.py

.PHONY: editor-test
.PHONY: desktop-test
.PHONY: service-config-test services-qemu-test services-uefi-qemu-test service-supervisor ipc-queue-test ipc-queue-qemu-test
ipc-queue-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel tests/test_ipc_queue.c -o build/test-ipc-queue
	./build/test-ipc-queue

ipc-queue-qemu-test: build ipc-queue-test
	python3 scripts/test-ipc-queue-qemu.py

service-supervisor:
	./scripts/build-aex-c.sh userspace/service_supervisor.c build/supervisor.aex supervisor userspace/service_config.c

service-config-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/service_config.c tests/test_service_config.c -o build/test-service-config
	./build/test-service-config

services-qemu-test: build service-config-test
	python3 scripts/test-services-qemu.py

services-uefi-qemu-test: build uefi-build service-config-test
	AETHER_SERVICE_UEFI=1 python3 scripts/test-services-qemu.py

desktop-test:
	mkdir -p build
	python3 tools/build-desktop-icons.py --check
	python3 tests/test_wallpaper.py
	python3 tests/test_desktop_art.py
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace/include tests/test_desktop.c -o build/test-desktop
	./build/test-desktop

.PHONY: file-preview-test
file-preview-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace tests/test_file_preview.c -o build/test-file-preview
	./build/test-file-preview

editor-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/editor_buffer.c tests/test_editor.c -o build/test-editor
	./build/test-editor

.PHONY: html-test browser-qemu-test https-browser-qemu-test
.PHONY: crypto-test crypto-qemu-test
.PHONY: tls-client-test tls-client-qemu-test
.PHONY: x509-test
.PHONY: rtc-test rtc-qemu-test
rtc-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Ikernel kernel/rtc.c -o build/libaether-rtc-test.so
	python3 tests/test_rtc.py

rtc-qemu-test: build uefi-build rtc-test
	python3 scripts/test-rtc-qemu.py

x509-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Iuserspace userspace/sha256.c userspace/rsa_verify.c -o build/libaether-rsa-test.so
	python3 tests/test_rsa_verify.py
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Iuserspace userspace/sha256.c userspace/rsa_verify.c userspace/x509_verify.c -o build/libaether-x509-test.so
	python3 tests/test_x509_verify.py

tls-client-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Iuserspace $(CRYPTO_SOURCES) userspace/tls13_client.c userspace/rsa_verify.c userspace/x509_verify.c tests/tls13_client_support.c -o build/libaether-tls-client-test.so
	python3 tests/test_tls13_client.py

tls-client-qemu-test: build uefi-build tls-client-test
	python3 scripts/test-tls-client-qemu.py

crypto-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Iuserspace $(CRYPTO_SOURCES) tests/test_crypto.c -o build/test-crypto
	./build/test-crypto
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Iuserspace $(CRYPTO_SOURCES) -o build/libaether-crypto-test.so
	python3 tests/test_crypto_differential.py

crypto-qemu-test: build uefi-build crypto-test
	python3 scripts/test-crypto-qemu.py

html-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/html_document.c userspace/html_layout.c userspace/html_forms.c tests/test_html.c -o build/test-html
	./build/test-html
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/html_document.c userspace/html_layout.c userspace/html_forms.c tests/test_html_forms.c -o build/test-html-forms
	./build/test-html-forms
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/browser_url.c tests/test_browser_url.c -o build/test-browser-url
	./build/test-browser-url

browser-qemu-test: uefi-build html-test
	python3 scripts/test-browser-qemu.py

https-browser-qemu-test: uefi-build html-test
	python3 scripts/test-browser-qemu.py --https

aex-test:
	python3 tests/test_aex.py
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/aex.c tests/test_aex_kernel.c -o build/test-aex-kernel
	./build/test-aex-kernel

net-packet-test:
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c tests/test_net_packet.c tests/test_ipv6_packet.c -o build/test-net-packet
	./build/test-net-packet

ipv6-control-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c tests/test_ipv6_control.c -o build/test-ipv6-control
	./build/test-ipv6-control

ipv6-neighbor-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c kernel/ipv6_neighbor.c tests/test_ipv6_neighbor.c -o build/test-ipv6-neighbor
	./build/test-ipv6-neighbor

neighbor-qemu-test:
	python3 ./scripts/test-virtio-net.py --neighbors --firmware both

dhcp6-qemu-test: uefi-build
	python3 ./scripts/test-virtio-net.py --dhcp --firmware both

dhcp6-info-qemu-test: uefi-build
	python3 ./scripts/test-virtio-net.py --dhcp-info --firmware both

dhcp6-dnsmasq-qemu-test: uefi-build
	python3 ./scripts/test-virtio-net.py --dhcp-server dnsmasq --firmware both

dhcp6-rebind-qemu-test: uefi-build
	python3 ./scripts/test-virtio-net.py --dhcp-server dnsmasq-rebind --firmware both

dhcp6-kea-qemu-test: uefi-build
	python3 ./scripts/test-virtio-net.py --dhcp-server kea --firmware both

ipv6-router-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c kernel/ipv6_neighbor.c kernel/ipv6_router.c tests/test_ipv6_router.c -o build/test-ipv6-router
	./build/test-ipv6-router

dhcp6-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/dhcp6.c tests/test_dhcp6.c -o build/test-dhcp6
	./build/test-dhcp6

ipv6-slaac-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c kernel/ipv6_slaac.c userspace/sha256.c userspace/slaac_iid.c tests/test_ipv6_slaac.c -o build/test-ipv6-slaac
	./build/test-ipv6-slaac

slaac-iid-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/sha256.c userspace/slaac_iid.c tests/test_slaac_iid.c -o build/test-slaac-iid
	./build/test-slaac-iid

ipv6-route-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c kernel/ipv6_neighbor.c kernel/ipv6_router.c kernel/ipv6_slaac.c kernel/ipv6_route.c tests/test_ipv6_route.c -o build/test-ipv6-route
	./build/test-ipv6-route

ipv6-udp-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_udp.c tests/test_ipv6_udp.c -o build/test-ipv6-udp
	./build/test-ipv6-udp

ipv4-udp-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv4_udp.c tests/test_ipv4_udp.c -o build/test-ipv4-udp
	./build/test-ipv4-udp

ipv4-arp-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv4_arp.c tests/test_ipv4_arp.c -o build/test-ipv4-arp
	./build/test-ipv4-arp

ipv4-acd-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace kernel/net_packet.c kernel/ipv4_arp.c userspace/ipv4_acd.c tests/test_ipv4_acd.c -o build/test-ipv4-acd
	./build/test-ipv4-acd

ipv4-route-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace kernel/ipv4_route.c tests/test_ipv4_route.c -o build/test-ipv4-route
	./build/test-ipv4-route

ipv4-neighbor-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv4_arp.c kernel/ipv4_neighbor.c tests/test_ipv4_neighbor.c -o build/test-ipv4-neighbor
	./build/test-ipv4-neighbor

ipv4-udp-endpoint-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace -Iuserspace/include kernel/net_packet.c kernel/ipv4_udp.c userspace/ipv4_udp_endpoint.c tests/test_ipv4_udp_endpoint.c -o build/test-ipv4-udp-endpoint
	./build/test-ipv4-udp-endpoint

ipv4-udp-socket-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace -Iuserspace/include -include tests/udp4_socket_test_syscalls.h userspace/udp4_socket.c tests/test_udp4_socket.c -o build/test-ipv4-udp-socket
	./build/test-ipv4-udp-socket

ipv4-udp-qemu-test:
	python3 ./scripts/test-virtio-net.py --ipv4-udp --firmware both

dhcp4-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/dhcp4.c tests/test_dhcp4.c -o build/test-dhcp4
	./build/test-dhcp4
	python3 tests/test_dhcp4_qemu_harness.py

.PHONY: dhcp4-qemu-test
dhcp4-qemu-test:
	python3 ./scripts/test-virtio-net.py --dhcp4 --firmware both

ipv6-reassembly-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace kernel/net_packet.c kernel/ipv6_packet.c userspace/ipv6_reassembly.c tests/test_ipv6_reassembly.c -o build/test-ipv6-reassembly
	./build/test-ipv6-reassembly

ipv6-tcp-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_tcp.c tests/test_ipv6_tcp.c -o build/test-ipv6-tcp
	./build/test-ipv6-tcp

tcp-qemu-test:
	python3 ./scripts/test-virtio-net.py --tcp --firmware both

tcp-pmtu-qemu-test:
	python3 ./scripts/test-virtio-net.py --tcp-pmtu --firmware both

tcp-stream-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace userspace/tcp_stream.c tests/test_tcp_stream.c -o build/test-tcp-stream
	./build/test-tcp-stream

tcp-service-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Iuserspace -Ikernel userspace/tcp_service.c userspace/tcp_stream.c userspace/siphash.c tests/test_tcp_service.c -Wl,--gc-sections -o build/test-tcp-service
	./build/test-tcp-service

dns-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/dns.c tests/test_dns.c -o build/test-dns
	./build/test-dns

.PHONY: http-test http-qemu-test
http-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/http.c tests/test_http.c -o build/test-http
	./build/test-http

http-qemu-test:
	python3 ./scripts/test-virtio-net.py --http --firmware both

dns-qemu-test:
	python3 ./scripts/test-virtio-net.py --dns --firmware both

dns-cache-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/dns.c userspace/dns_cache.c tests/test_dns_cache.c -o build/test-dns-cache
	./build/test-dns-cache

random-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/random.c tests/test_random.c -o build/test-random
	./build/test-random

siphash-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/siphash.c tests/test_siphash.c -o build/test-siphash
	./build/test-siphash

random-qemu-test:
	AETHER_QEMU_CPU=EPYC-v4 python3 ./scripts/test-virtio-net.py --random --firmware both
	AETHER_QEMU_CPU=EPYC-v4,-rdrand python3 ./scripts/test-virtio-net.py --random --firmware both

udp-endpoint-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace -Ikernel -include tests/udp_test_syscalls.h kernel/net_packet.c kernel/ipv6_packet.c kernel/ipv6_control.c kernel/ipv6_neighbor.c userspace/udp_endpoint.c tests/test_udp_endpoint.c -o build/test-udp-endpoint
	./build/test-udp-endpoint

udp-large-qemu-test:
	python3 ./scripts/test-virtio-net.py --udp-large --firmware both

udp-qemu-test:
	python3 ./scripts/test-virtio-net.py --udp --firmware both

afs-mount-test:
	./scripts/test-afs-mount.sh

user-session-test:
	./scripts/test-user-session.sh

preemption-test: build
	./scripts/test-preemption.sh

blocking-input-test:
	./scripts/test-blocking-input.sh

blocking-ipc-test:
	./scripts/test-blocking-ipc.sh

ipc-service-test:
	./scripts/test-ipc-service.sh

runtime-console-test: uefi-build
	python3 ./scripts/test-uefi-runtime-console.py

uefi-compositor-service-test: uefi-build
	python3 ./scripts/test-uefi-user-compositor.py

.PHONY: smp-desktop-test
smp-desktop-test: uefi-build
	AETHER_QEMU_SMP=4 python3 ./scripts/test-uefi-user-compositor.py

.PHONY: desktop-art-qemu-test
desktop-art-qemu-test: uefi-build
	python3 scripts/test-desktop-art-qemu.py

.PHONY: tlb-qemu-test
tlb-qemu-test:
	AETHER_TEST_TLB=1 AETHER_BUILD_DIR="$(CURDIR)/build/tlb-test" ./scripts/build-uefi.sh
	python3 ./scripts/test-tlb-qemu.py

clean:
	rm -f build/*

.PHONY: acpi-test acpi-qemu-test reboot-qemu-test power-qemu-test xhci-test xhci-qemu-test
.PHONY: cpu-test cpu-qemu-test
.PHONY: host-kvm-test
.PHONY: nvme-qemu-test
.PHONY: hda-qemu-test
hda-qemu-test:
	AETHER_TEST_HDA=1 ./scripts/build-uefi.sh
	python3 scripts/test-hda-qemu.py

nvme-qemu-test: uefi-build
	python3 scripts/test-nvme-qemu.py

cpu-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/cpu.c tests/test_cpu.c -o build/test-cpu
	./build/test-cpu

cpu-qemu-test: build uefi-build cpu-test
	python3 scripts/test-cpu-qemu.py

host-kvm-test: build uefi-build
	python3 scripts/test-host-kvm.py

acpi-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/acpi.c tests/test_acpi.c -o build/test-acpi
	./build/test-acpi

acpi-qemu-test: build uefi-build acpi-test
	python3 scripts/test-acpi-qemu.py

power-qemu-test: build uefi-build acpi-test
	python3 scripts/test-reboot-qemu.py

reboot-qemu-test: power-qemu-test

xhci-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Ikernel kernel/xhci.c tests/test_xhci.c -Wl,--gc-sections -o build/test-xhci
	./build/test-xhci

keyboard-hid-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace/include kernel/keyboard.c tests/test_keyboard_hid.c -o build/test-keyboard-hid
	./build/test-keyboard-hid

.PHONY: mouse-hid-test
mouse-hid-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel -Iuserspace/include kernel/mouse.c tests/test_mouse_hid.c -o build/test-mouse-hid
	./build/test-mouse-hid

xhci-qemu-test: build uefi-build xhci-test
	python3 scripts/test-xhci-qemu.py

.PHONY: lapic-qemu-test
lapic-qemu-test: uefi-build
	python3 scripts/test-lapic-qemu.py

.PHONY: ioapic-test
ioapic-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/ioapic.c tests/test_ioapic.c -o build/test-ioapic
	./build/test-ioapic

.PHONY: ioapic-qemu-test
ioapic-qemu-test: lapic-qemu-test
	AETHER_EXPECT_IOAPIC=1 $(MAKE) blocking-input-test uefi-compositor-service-test
	AETHER_FORCE_PIC=1 AETHER_EXPECT_PIC=1 $(MAKE) blocking-input-test

.PHONY: smp-qemu-test
smp-qemu-test:
	./scripts/build-uefi.sh
	python3 scripts/test-smp-qemu.py

.PHONY: threads-qemu-test
threads-qemu-test: build uefi-build
	python3 scripts/test-threads-qemu.py

.PHONY: memory-qemu-test
memory-qemu-test: build uefi-build
	python3 scripts/test-memory-qemu.py

.PHONY: user-memory-test
user-memory-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel kernel/user_memory.c tests/test_user_memory.c -o build/test-user-memory
	./build/test-user-memory

test: user-memory-test

.PHONY: futex-qemu-test
futex-qemu-test: build uefi-build
	python3 scripts/test-futex-qemu.py

.PHONY: fpu-qemu-test
fpu-qemu-test: build uefi-build
	python3 scripts/test-fpu-qemu.py

.PHONY: tls-qemu-test
tls-qemu-test: build uefi-build
	python3 scripts/test-tls-qemu.py

.PHONY: storage-writes-qemu-test
storage-writes-qemu-test:
	python3 scripts/test-storage-writes.py

.PHONY: journal-async-qemu-test
journal-async-qemu-test:
	python3 scripts/test-journal-async.py

.PHONY: gpt-test gpt-qemu-test
test: gpt-test
gpt-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Ikernel kernel/gpt.c kernel/bios_boot.c -o build/libaether-gpt-test.so
	python3 tests/test_gpt.py

gpt-qemu-test: uefi-build gpt-test
	python3 scripts/test-gpt-qemu.py

.PHONY: system-disk system-disk-qemu-test
system-disk: desktop-image
	python3 tools/system_disk.py build/AETHER-UEFI.img build/AETHER-desktop.afs build/AETHER-system.raw --replace \
		--bios-mbr build/gpt-boot.bin --bios-stage build/gpt-stage.bin --bios-payload build/stage2.bin

system-disk-qemu-test: system-disk
	python3 scripts/test-system-disk-qemu.py
	python3 scripts/test-desktop-image-qemu.py --system-disk

.PHONY: xhci-hid-qemu-test xhci-high-speed-keyboard-uefi-qemu-test xhci-poll-fallback-qemu-test
xhci-hid-qemu-test: system-disk
	python3 scripts/test-xhci-hid-qemu.py

xhci-high-speed-keyboard-uefi-qemu-test: system-disk keyboard-hid-test
	AETHER_XHCI_FIRMWARE=UEFI AETHER_XHCI_KEYBOARD_SPEED=high python3 scripts/test-xhci-hid-qemu.py

xhci-poll-fallback-qemu-test:
	AETHER_FORCE_PIC=1 AETHER_XHCI_IRQ_EXPECTED=0 $(MAKE) xhci-hid-qemu-test

.PHONY: xhci-full-speed-keyboard-qemu-test
xhci-full-speed-keyboard-qemu-test: system-disk keyboard-hid-test
	AETHER_XHCI_KEYBOARD_SPEED=full python3 scripts/test-xhci-hid-qemu.py

.PHONY: xhci-full-speed-keyboard-uefi-qemu-test
xhci-full-speed-keyboard-uefi-qemu-test: system-disk keyboard-hid-test
	AETHER_XHCI_FIRMWARE=UEFI AETHER_XHCI_KEYBOARD_SPEED=full python3 scripts/test-xhci-hid-qemu.py

.PHONY: xhci-mouse-qemu-test xhci-high-speed-mouse-uefi-qemu-test
xhci-mouse-qemu-test: system-disk mouse-hid-test
	python3 scripts/test-xhci-mouse-qemu.py

xhci-high-speed-mouse-uefi-qemu-test: system-disk mouse-hid-test xhci-test
	AETHER_XHCI_FIRMWARE=UEFI AETHER_XHCI_MOUSE_SPEED=high python3 scripts/test-xhci-mouse-qemu.py

.PHONY: xhci-full-speed-mouse-qemu-test
xhci-full-speed-mouse-qemu-test: system-disk mouse-hid-test xhci-test
	AETHER_XHCI_MOUSE_SPEED=full python3 scripts/test-xhci-mouse-qemu.py

.PHONY: xhci-full-speed-mouse-uefi-qemu-test
xhci-full-speed-mouse-uefi-qemu-test: system-disk mouse-hid-test xhci-test
	AETHER_XHCI_FIRMWARE=UEFI AETHER_XHCI_MOUSE_SPEED=full python3 scripts/test-xhci-mouse-qemu.py

.PHONY: xhci-multi-qemu-test
xhci-multi-qemu-test: system-disk keyboard-hid-test mouse-hid-test
	python3 scripts/test-xhci-multi-qemu.py

.PHONY: xhci-multi-uefi-qemu-test
xhci-multi-uefi-qemu-test: system-disk keyboard-hid-test mouse-hid-test
	AETHER_XHCI_FIRMWARE=UEFI python3 scripts/test-xhci-multi-qemu.py

.PHONY: xhci-multi-full-speed-hotplug-qemu-test
xhci-multi-full-speed-hotplug-qemu-test: system-disk keyboard-hid-test mouse-hid-test
	AETHER_XHCI_HOTPLUG_SPEED=full python3 scripts/test-xhci-multi-qemu.py

.PHONY: xhci-multi-full-speed-hotplug-uefi-qemu-test
xhci-multi-full-speed-hotplug-uefi-qemu-test: system-disk keyboard-hid-test mouse-hid-test
	AETHER_XHCI_FIRMWARE=UEFI AETHER_XHCI_HOTPLUG_SPEED=full python3 scripts/test-xhci-multi-qemu.py

.PHONY: bios-system-disk-qemu-test
bios-system-disk-qemu-test: system-disk
	python3 scripts/test-bios-system-disk-qemu.py
	python3 scripts/test-desktop-image-qemu.py --system-disk --bios

.PHONY: system-disk-4k system-disk-4k-qemu-test
system-disk-4k: desktop-image
	python3 scripts/build-system-disk-4k.py

system-disk-4k-qemu-test: system-disk-4k
	python3 scripts/test-system-disk-4k-qemu.py

.PHONY: afs-rename-qemu-test
afs-rename-qemu-test: build uefi-build
	python3 scripts/test-afs-rename-qemu.py

.PHONY: afs-rename-fault-test
afs-rename-fault-test:
	mkdir -p build
	python3 scripts/test-afs-rename-qemu.py --fault

.PHONY: files-rename-qemu-test
files-rename-qemu-test: desktop-image
	python3 scripts/test-files-rename-qemu.py

.PHONY: afs-delete-qemu-test afs-delete-fault-test
afs-delete-qemu-test: build uefi-build
	python3 scripts/test-afs-delete-qemu.py

afs-delete-fault-test:
	mkdir -p build
	python3 scripts/test-afs-delete-qemu.py --fault

.PHONY: compositor-benchmark
compositor-benchmark: uefi-build
	python3 scripts/test-compositor-benchmark.py

.PHONY: afs-path-qemu-test
afs-path-qemu-test: build uefi-build
	python3 scripts/test-afs-path-qemu.py

.PHONY: afs-path-fault-qemu-test
afs-path-fault-qemu-test:
	python3 scripts/test-afs-path-fault-qemu.py

.PHONY: afs-path-cap-qemu-test afs-revocation-qemu-test
afs-path-cap-qemu-test: build uefi-build
	python3 scripts/test-afs-path-cap-qemu.py

afs-revocation-qemu-test: build uefi-build
	python3 scripts/test-afs-revocation-qemu.py

.PHONY: system-image-verify-test
system-image-verify-test: system-disk
	python3 scripts/test-verify-system-disk.py

.PHONY: update-test update-qemu-test
update-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared -Iuserspace userspace/update_manifest.c userspace/sha256.c userspace/rsa_verify.c -o build/libaether-update-test.so
	python3 tests/test_update_manifest.py

update-qemu-test: uefi-build update-test
	python3 scripts/test-update-qemu.py

.PHONY: boot-state-test secure-uefi-test secureboot-uefi-image firmware-secureboot-qemu-test
boot-state-test: | build/tmp
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fPIC -shared boot/boot_state.c userspace/sha256.c -o build/libaether-boot-state.so
	python3 tests/test_boot_state.py
	python3 tests/test_boot_slots_afs.py

secure-uefi-test: boot-state-test
	python3 scripts/test-secure-uefi.py

secureboot-uefi-image:
	python3 scripts/build-secureboot-uefi.py

firmware-secureboot-qemu-test: uefi-build
	python3 scripts/test-firmware-secureboot-qemu.py

.PHONY: terminal-test
terminal-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace tests/test_terminal.c -o build/test-terminal
	./build/test-terminal

.PHONY: terminal-env-test
terminal-env-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace tests/test_terminal_env.c -o build/test-terminal-env
	./build/test-terminal-env

.PHONY: terminal-script-test
terminal-script-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace tests/test_terminal_script.c -o build/test-terminal-script
	./build/test-terminal-script

.PHONY: task-input-test
task-input-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Ikernel tests/test_task_input.c -o build/test-task-input
	./build/test-task-input

.PHONY: terminal-pipeline-test
terminal-pipeline-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/terminal_pipeline.c tests/test_terminal_pipeline.c -o build/test-terminal-pipeline
	./build/test-terminal-pipeline

.PHONY: arcade-test
arcade-test:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iuserspace userspace/arcade_core.c tests/test_arcade.c -o build/test-arcade
	./build/test-arcade

.PHONY: launcher-test launcher-qemu-test
launcher-test:
	mkdir -p build
	python3 -m unittest discover -s tests -p test_launcher_state.py -v

launcher-qemu-test:
	python3 scripts/test-launcher-qemu.py
