#include <stdint.h>
#include <stddef.h>
#include "boot_info.h"
#include "bios_boot.h"
#include "acpi.h"
#include "lapic.h"
#include "smp.h"
#include "kernel_lock.h"
#include "tlb.h"
#include "ioapic.h"
#include "interrupts.h"
#include "memory.h"
#include "vm.h"
#include "syscall.h"
#include "heap.h"
#include "task.h"
#include "pci.h"
#include "hda.h"
#include "xhci.h"
#include "virtio_blk.h"
#include "block.h"
#include "nvme.h"
#include "afs.h"
#include "uart.h"
#include "keyboard.h"
#include "mouse.h"
#include "net_packet.h"
#include "virtio_net.h"
#include "framebuffer.h"
#include "compositor.h"
#include "fpu.h"
#include "cpu.h"
#include "tls.h"
#include "rtc.h"
#include "efi_runtime.h"

#define VGA_WIDTH 80u
#define VGA_HEIGHT 25u
#define COLOR 0x0b00u
#define UART_COM1 0x3f8u

#ifndef AETHER_TEST_EXCEPTION
#define AETHER_TEST_EXCEPTION 0
#endif
#ifndef AETHER_TEST_VIRTIO_BLK
#define AETHER_TEST_VIRTIO_BLK 0
#endif
#ifndef AETHER_TEST_VIRTIO_NET
#define AETHER_TEST_VIRTIO_NET 0
#endif
#ifndef AETHER_TEST_AFS_MOUNT
#define AETHER_TEST_AFS_MOUNT 0
#endif
#ifndef AETHER_TEST_INPUT_BLOCK
#define AETHER_TEST_INPUT_BLOCK 0
#endif
#ifndef AETHER_FORCE_PIC
#define AETHER_FORCE_PIC 0
#endif

static volatile uint16_t *const vga = (volatile uint16_t *)0xb8000;

static void serial_puts(const char *s);
static void serial_put_u64(uint64_t value);

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void serial_init(void) {
    outb(UART_COM1 + 1u, 0x00u); /* Disable UART interrupts. */
    outb(UART_COM1 + 3u, 0x80u); /* Enable divisor latch. */
    outb(UART_COM1 + 0u, 0x03u); /* 38400 baud at the conventional 115200 clock. */
    outb(UART_COM1 + 1u, 0x00u);
    outb(UART_COM1 + 3u, 0x03u); /* 8 data bits, no parity, one stop bit. */
    outb(UART_COM1 + 2u, 0xc7u); /* Enable and clear FIFOs. */
    outb(UART_COM1 + 4u, 0x0bu);
}

#if AETHER_TEST_AFS_MOUNT == 0 && (AETHER_TEST_VIRTIO_BLK == 0 || AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4)
static enum aether_ioapic_result timer_init(void) {
    /* Remap the PIC; enable PIT, PS/2 keyboard when present, and COM1 RX. */
    __asm__ volatile("cli" ::: "memory");
    outb(0x21u, 0xffu);
    outb(0xa1u, 0xffu);
    outb(0x20u, 0x11u);
    outb(0x80u, 0u);
    outb(0xa0u, 0x11u);
    outb(0x80u, 0u);
    outb(0x21u, 0x20u);
    outb(0x80u, 0u);
    outb(0xa1u, 0x28u);
    outb(0x80u, 0u);
    outb(0x21u, 0x04u);
    outb(0x80u, 0u);
    outb(0xa1u, 0x02u);
    outb(0x80u, 0u);
    outb(0x21u, 0x01u);
    outb(0x80u, 0u);
    outb(0xa1u, 0x01u);
    outb(0x80u, 0u);
    bool keyboard_ready = aether_keyboard_init();
    bool mouse_ready = aether_mouse_init();
    if (mouse_ready) {
        serial_puts("AETHER PS/2 mouse packet bytes=");
        serial_put_u64(aether_mouse_packet_size());
        serial_puts("\n");
    }
    uint8_t master_mask = keyboard_ready ? 0xecu : 0xeeu;
    if (mouse_ready) master_mask &= (uint8_t)~0x04u;
    outb(0x21u, master_mask);
    outb(0xa1u, mouse_ready ? 0xefu : 0xffu);
    outb(0x43u, 0x36u);
    uint16_t divisor = 11932u;
    outb(0x40u, (uint8_t)divisor);
    outb(0x40u, (uint8_t)(divisor >> 8));
    if (!AETHER_FORCE_PIC) {
        const struct aether_acpi_topology *acpi = aether_acpi_topology();
        if (acpi && aether_lapic_timer_init(acpi->lapic_address))
            outb(0x21u, (uint8_t)(master_mask | 1u));
    }
    enum aether_ioapic_result routes = AETHER_IOAPIC_UNAVAILABLE;
    if (aether_lapic_timer_active()) {
        routes = aether_ioapic_init(keyboard_ready, mouse_ready);
        if (routes == AETHER_IOAPIC_READY) {
            outb(0x21u, 0xffu);
            outb(0xa1u, 0xffu);
        }
    }
    aether_uart_rx_enable();
    return routes;
}
#endif

static void serial_putc(char c) {
    for (uint32_t spin = 0; spin < 5000000u; ++spin) {
        if ((inb(UART_COM1 + 5u) & 0x20u) != 0u) {
            outb(UART_COM1, (uint8_t)c);
            return;
        }
    }
}

static void serial_puts(const char *s) {
    while (*s) {
        if (*s == '\n') {
            serial_putc('\r');
        }
        serial_putc(*s++);
    }
}

static void serial_put_u64(uint64_t value) {
    char digits[20];
    size_t count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0 && count < sizeof(digits));
    while (count != 0) serial_putc(digits[--count]);
}

static void serial_put_i64(int64_t value) {
    if (value < 0) {
        serial_putc('-');
        serial_put_u64((uint64_t)(-(value + 1)) + 1u);
    } else serial_put_u64((uint64_t)value);
}

static void serial_put_hex_u64(uint64_t value) {
    static const char digits[] = "0123456789abcdef";
    for (int shift = 60; shift >= 0; shift -= 4)
        serial_putc(digits[(value >> shift) & 0x0fu]);
}

static void serial_put_hex_width(uint32_t value, uint8_t digits_count) {
    static const char digits[] = "0123456789abcdef";
    for (int shift = ((int)digits_count - 1) * 4; shift >= 0; shift -= 4)
        serial_putc(digits[(value >> shift) & 0x0fu]);
}

static void serial_put_register(const char *name, uint64_t value) {
    serial_puts(name);
    serial_puts("=0x");
    serial_put_hex_u64(value);
    serial_putc(' ');
}

static bool dispatch_xhci_hid_input(void) {
    static uint8_t report[1024];
    static bool observed_key;
    static uint8_t observed_mouse_events;
    static bool observed_report;
    static bool polling_reported;
    static uint32_t seen_completions;
    uint8_t disconnected_slot = 0, disconnected_port = 0, port_speed = 0;
    enum aether_xhci_device_event device_event =
        aether_xhci_poll_device_event(&disconnected_slot, &disconnected_port,
                                      &port_speed);
    if (device_event == AETHER_XHCI_DEVICE_EVENT_DISCONNECTED) {
        serial_puts("AETHER XHCI DEVICE DISCONNECTED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" disable pending\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_SLOT_RELEASED) {
        serial_puts("AETHER XHCI SLOT RELEASED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" DMA reclaimed\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_DISABLE_FAILED) {
        serial_puts("AETHER XHCI SLOT DISABLE FAILED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" DMA retained\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_PORT_RESET_READY) {
        serial_puts("AETHER XHCI HOTPLUG PORT RESET READY port=");
        serial_put_u64(disconnected_port);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" enable slot pending\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_SLOT_ENABLED) {
        serial_puts("AETHER XHCI HOTPLUG SLOT ENABLED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" address pending\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_ENABLE_FAILED) {
        serial_puts("AETHER XHCI HOTPLUG SLOT ENABLE FAILED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts("\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_DEVICE_ADDRESSED) {
        serial_puts("AETHER XHCI HOTPLUG DEVICE ADDRESSED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" endpoint 0 ready\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_ADDRESS_FAILED) {
        serial_puts("AETHER XHCI HOTPLUG ADDRESS FAILED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" cleanup pending\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_ENUMERATED) {
        serial_puts("AETHER XHCI HOTPLUG DEVICE ENUMERATED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" no boot HID\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_HID_READY) {
        serial_puts("AETHER XHCI HOTPLUG HID READY port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" endpoint configured\n");
    } else if (device_event == AETHER_XHCI_DEVICE_EVENT_ENUMERATION_FAILED) {
        serial_puts("AETHER XHCI HOTPLUG ENUMERATION FAILED port=");
        serial_put_u64(disconnected_port);
        serial_puts(" slot=");
        serial_put_u64(disconnected_slot);
        serial_puts(" speed=");
        serial_put_u64(port_speed);
        serial_puts(" cleanup pending\n");
    }
    if (!polling_reported) {
        serial_puts("AETHER XHCI HID polling active ep-state=");
        serial_put_u64(aether_xhci_hid_endpoint_state());
        serial_puts(" dequeue=");
        serial_put_hex_u64(aether_xhci_hid_endpoint_dequeue());
        serial_puts("\n");
        polling_reported = true;
    }
    uint16_t length = 0;
    uint8_t protocol = 0;
    bool completed = aether_xhci_poll_hid_report(report, sizeof(report),
                                                 &length, &protocol);
    uint32_t completions = aether_xhci_hid_completion_count();
    if (completions != seen_completions) {
        serial_puts("AETHER XHCI HID transfer completion code=");
        serial_put_u64(aether_xhci_hid_last_completion());
        serial_puts(" count="); serial_put_u64(completions);
        serial_puts("\n");
        seen_completions = completions;
    }
    if (!completed)
        return false;
    if (!observed_report) {
        serial_puts("AETHER XHCI HID report received bytes=");
        serial_put_u64(length); serial_puts("\n");
        observed_report = true;
    }
    uint64_t owner = aether_task_graphics_input_owner();
    bool received;
    if (protocol == 1u) {
        received = aether_keyboard_handle_hid_report(owner, report, length);
    } else if (protocol == 2u) {
        received = aether_mouse_handle_hid_report(owner, report, length);
        if (received && observed_mouse_events < 8u) {
            serial_puts("AETHER XHCI HID mouse input observed dx=");
            serial_put_i64((int8_t)report[1]);
            serial_puts(" dy=");
            serial_put_i64(-(int16_t)(int8_t)report[2]);
            serial_puts(" buttons=");
            serial_put_u64(report[0] & 7u);
            serial_puts("\n");
            ++observed_mouse_events;
        }
    } else return false;
    if (received) {
        if (protocol == 1u) {
            aether_task_console_input_ready();
            if (!observed_key) {
                serial_puts("AETHER XHCI HID keyboard input observed\n");
                observed_key = true;
            }
        }
    }
    return received;
}

static void report_xhci_controller(void) {
    struct aether_xhci_capabilities xhci;
    enum aether_xhci_probe_result result = aether_xhci_probe(&xhci);
    if (result == AETHER_XHCI_FOUND) {
        serial_puts("AETHER XHCI CAPABILITIES version=");
        serial_put_hex_width(xhci.version, 4);
        serial_puts(" slots="); serial_put_u64(xhci.max_slots);
        serial_puts(" ports="); serial_put_u64(xhci.max_ports);
        serial_puts(" interrupters="); serial_put_u64(xhci.max_interrupters);
        serial_puts(" bar="); serial_put_hex_u64(xhci.bar_base);
        serial_puts(" length="); serial_put_u64(xhci.bar_length);
        serial_puts("\n");
        if (!aether_xhci_initialize(&xhci)) {
            serial_puts("AETHER XHCI INITIALIZATION FAILED; USB INPUT DISABLED\n");
            return;
        }
        serial_puts("AETHER XHCI INITIALIZED command-ring=256 event-ring=256 "
                    "polling slot-command-test=PASS\n");
        uint32_t connected = 0;
        for (uint16_t port = 1; port <= xhci.max_ports; ++port) {
            struct aether_xhci_port_status status;
            const volatile uint8_t *bar = (const volatile uint8_t *)xhci.mapped_address;
            if (!aether_xhci_read_port(bar, xhci.bar_length, &xhci,
                                       (uint8_t)port, &status)) {
                serial_puts("AETHER XHCI PORT READ FAILED\n");
                break;
            }
            if (!status.connected) continue;
            ++connected;
            serial_puts("AETHER XHCI PORT port="); serial_put_u64(port);
            serial_puts(" connected=1 enabled="); serial_put_u64(status.enabled);
            serial_puts(" speed="); serial_put_u64(status.speed);
            serial_puts(" overcurrent="); serial_put_u64(status.overcurrent);
            serial_puts("\n");
            struct aether_xhci_device device;
            if (aether_xhci_enumerate_port(&xhci, (uint8_t)port, &device)) {
                serial_puts("AETHER XHCI DEVICE DESCRIPTOR READ port=");
                serial_put_u64(device.port);
                serial_puts(" slot="); serial_put_u64(device.slot_id);
                serial_puts(" speed="); serial_put_u64(device.speed);
                serial_puts(" bytes="); serial_put_u64(device.descriptor_bytes);
                serial_puts(" ep0-max-packet=");
                serial_put_u64(device.ep0_max_packet);
                serial_puts(" vid="); serial_put_hex_width(device.vendor_id, 4);
                serial_puts(" pid="); serial_put_hex_width(device.product_id, 4);
                serial_puts(" hid-stage="); serial_put_u64(device.hid_setup_stage);
                serial_puts("\n");
                if (device.has_boot_hid) {
                    serial_puts("AETHER XHCI BOOT HID interface=");
                    serial_put_u64(device.hid.interface_number);
                    serial_puts(" protocol=");
                    serial_put_u64(device.hid.protocol);
                    serial_puts(" endpoint=");
                    serial_put_hex_width(device.hid.endpoint_address, 2);
                    serial_puts(" max-packet=");
                    serial_put_u64(device.hid.max_packet_size);
                    serial_puts(" interval=");
                    serial_put_u64(device.hid.interval);
                    serial_puts(" configuration=");
                    serial_put_u64(device.hid.configuration_value);
                    serial_puts("\n");
                }
            } else {
                serial_puts("AETHER XHCI DEVICE ENUMERATION FAILED port=");
                serial_put_u64(port); serial_puts("\n");
            }
        }
        serial_puts("AETHER XHCI PORT SUMMARY connected=");
        serial_put_u64(connected); serial_puts("\n");
    } else if (result == AETHER_XHCI_INVALID) {
        serial_puts("AETHER XHCI CAPABILITIES INVALID bar=");
        serial_put_hex_u64(xhci.bar_base);
        serial_puts(" length="); serial_put_u64(xhci.bar_length);
        serial_puts(" cap="); serial_put_hex_width(xhci.operational_offset, 2);
        serial_puts(" ver="); serial_put_hex_width(xhci.version, 4);
        serial_puts(" slots="); serial_put_u64(xhci.max_slots);
        serial_puts(" ports="); serial_put_u64(xhci.max_ports);
        serial_puts(" intr="); serial_put_u64(xhci.max_interrupters);
        serial_puts(" rt="); serial_put_hex_width(xhci.runtime_offset, 8);
        serial_puts(" db="); serial_put_hex_width(xhci.doorbell_offset, 8);
        serial_puts("; controller left untouched\n");
    } else serial_puts("AETHER XHCI CONTROLLER ABSENT\n");
}

struct aether_idt_gate {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t attributes;
    uint16_t offset_middle;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed));

struct aether_idtr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct aether_tss {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t io_map_base;
} __attribute__((packed));

_Static_assert(sizeof(struct aether_idt_gate) == 16, "IDT gate layout");
_Static_assert(sizeof(struct aether_tss) == 104, "x86-64 TSS layout");
_Static_assert(offsetof(struct aether_tss, ist) == 36, "TSS IST offset");

static struct aether_idt_gate idt[256] __attribute__((aligned(16)));
static struct aether_tss tss __attribute__((aligned(16)));
static struct aether_boot_info bios_boot_info;
uintptr_t aether_ring3_saved_rsp;
static volatile uint32_t ring3_test_active;
static const struct aether_vm_space *ring3_active_space;
static volatile uint32_t ring3_syscall_count;
static volatile uint32_t ring3_fault_seen;
static volatile uint64_t ring3_fault_error;
static volatile uint64_t ring3_fault_cr2;
static volatile uint64_t ring3_fault_rip;
static volatile uint64_t ring3_fault_cs;
static volatile uint64_t ring3_fault_user_rsp;
static volatile uint64_t ring3_fault_user_ss;
static volatile uint32_t ring3_guard_seen;
static volatile uint64_t ring3_guard_error;
static volatile uint64_t ring3_guard_cr2;
static volatile uint64_t ring3_guard_rip;
static volatile uint64_t ring3_guard_fault_rip;
static volatile uint64_t ring3_guard_resume_rip;
static volatile uint64_t ring3_guard_address;
static volatile uint32_t ring3_nx_seen;
static volatile uint64_t ring3_nx_error;
static volatile uint64_t ring3_nx_cr2;
static volatile uint64_t ring3_nx_rip;
static volatile uint64_t ring3_nx_fault_rip;
static volatile uint64_t ring3_nx_resume_rip;
static volatile uint64_t ring3_nx_address;

extern uint64_t aether_gdt_start[];
extern uint64_t aether_tss_descriptor[];
extern uintptr_t aether_exception_link_addresses[];
extern uintptr_t aether_uart_link_address[];
extern uintptr_t aether_keyboard_link_address[];
extern uintptr_t aether_mouse_link_address[];
extern uintptr_t aether_lapic_link_addresses[];
extern uintptr_t aether_virtio_net_link_address[];
extern uintptr_t aether_virtio_blk_link_address[];
extern uintptr_t aether_nvme_link_address[];
extern uintptr_t aether_xhci_link_address[];
extern uint8_t _start[];
extern uint8_t kernel_end[];
extern uint8_t __kernel_text_start[];
extern uint8_t __kernel_text_end[];
extern uint8_t __kernel_rodata_start[];
extern uint8_t __kernel_rodata_end[];
extern uint8_t __kernel_data_start[];
extern uint8_t __kernel_data_end[];
extern uint8_t kernel_stack_top[];
extern uint8_t aether_double_fault_stack_bottom[];
extern uint8_t aether_double_fault_stack_top[];
extern uint8_t aether_ring3_stack_top[];
extern uint8_t aether_user_test_start[];
extern uint8_t aether_user_test_supervisor_load[];
extern uint8_t aether_user_test_end[];
extern uint8_t aether_user_test_guard_load[];
extern uint8_t aether_user_test_guard_resume[];
extern uint8_t aether_user_test_nx_jump[];
extern uint8_t aether_user_test_nx_resume[];
extern uintptr_t aether_syscall_link_address[];

void aether_install_exceptions(void) {
    tss.rsp0 = (uintptr_t)kernel_stack_top;
    tss.ist[0] = (uintptr_t)aether_double_fault_stack_top;
    tss.io_map_base = sizeof(tss);

    uintptr_t tss_base = (uintptr_t)&tss;
    uint64_t tss_limit = sizeof(tss) - 1u;
    aether_tss_descriptor[0] =
        (tss_limit & 0xffffu) |
        ((tss_base & 0xffffffu) << 16) |
        (UINT64_C(0x89) << 40) |
        ((tss_limit & 0xf0000u) << 32) |
        ((tss_base & 0xff000000u) << 32);
    aether_tss_descriptor[1] = (uint64_t)(tss_base >> 32);
    __asm__ volatile("ltr %0" : : "r"((uint16_t)0x18u) : "memory");

    uintptr_t image_base = (uintptr_t)_start;
    for (uint32_t vector = 0; vector < 32; ++vector) {
        uintptr_t address = image_base +
            (aether_exception_link_addresses[vector] - AETHER_KERNEL_LINK_BASE);
        idt[vector].offset_low = (uint16_t)address;
        idt[vector].selector = 0x08u;
        idt[vector].ist = vector == 8u ? 1u : 0u;
        idt[vector].attributes = 0x8eu;
        idt[vector].offset_middle = (uint16_t)(address >> 16);
        idt[vector].offset_high = (uint32_t)(address >> 32);
        idt[vector].reserved = 0;
    }

    uintptr_t timer_address = image_base +
        (aether_exception_link_addresses[32] - AETHER_KERNEL_LINK_BASE);
    idt[32].offset_low = (uint16_t)timer_address;
    idt[32].selector = 0x08u;
    idt[32].ist = 0;
    idt[32].attributes = 0x8eu;
    idt[32].offset_middle = (uint16_t)(timer_address >> 16);
    idt[32].offset_high = (uint32_t)(timer_address >> 32);
    idt[32].reserved = 0;

    uintptr_t uart_address = image_base +
        (aether_uart_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[36].offset_low = (uint16_t)uart_address;
    idt[36].selector = 0x08u;
    idt[36].ist = 0;
    idt[36].attributes = 0x8eu;
    idt[36].offset_middle = (uint16_t)(uart_address >> 16);
    idt[36].offset_high = (uint32_t)(uart_address >> 32);
    idt[36].reserved = 0;

    uintptr_t keyboard_address = image_base +
        (aether_keyboard_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[33].offset_low = (uint16_t)keyboard_address;
    idt[33].selector = 0x08u;
    idt[33].ist = 0;
    idt[33].attributes = 0x8eu;
    idt[33].offset_middle = (uint16_t)(keyboard_address >> 16);
    idt[33].offset_high = (uint32_t)(keyboard_address >> 32);
    idt[33].reserved = 0;

    uintptr_t mouse_address = image_base +
        (aether_mouse_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[44].offset_low = (uint16_t)mouse_address;
    idt[44].selector = 0x08u;
    idt[44].ist = 0;
    idt[44].attributes = 0x8eu;
    idt[44].offset_middle = (uint16_t)(mouse_address >> 16);
    idt[44].offset_high = (uint32_t)(mouse_address >> 32);
    idt[44].reserved = 0;

    const unsigned lapic_vectors[] = {AETHER_LAPIC_TIMER_VECTOR, AETHER_LAPIC_SPURIOUS_VECTOR,
                                      AETHER_TLB_VECTOR};
    for (unsigned i = 0; i < 3; ++i) {
        unsigned vector = lapic_vectors[i];
        uintptr_t address = image_base + (aether_lapic_link_addresses[i] - AETHER_KERNEL_LINK_BASE);
        idt[vector].offset_low = (uint16_t)address;
        idt[vector].selector = 0x08u;
        idt[vector].ist = 0;
        idt[vector].attributes = 0x8eu;
        idt[vector].offset_middle = (uint16_t)(address >> 16);
        idt[vector].offset_high = (uint32_t)(address >> 32);
        idt[vector].reserved = 0;
    }
    uintptr_t net_irq_address = image_base +
        (aether_virtio_net_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[AETHER_VIRTIO_NET_VECTOR] = (struct aether_idt_gate){
        .offset_low = (uint16_t)net_irq_address, .selector = 0x08u,
        .attributes = 0x8eu, .offset_middle = (uint16_t)(net_irq_address >> 16),
        .offset_high = (uint32_t)(net_irq_address >> 32)
    };
    uintptr_t blk_irq_address = image_base +
        (aether_virtio_blk_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[AETHER_VIRTIO_BLK_VECTOR] = (struct aether_idt_gate){
        .offset_low = (uint16_t)blk_irq_address, .selector = 0x08u,
        .attributes = 0x8eu, .offset_middle = (uint16_t)(blk_irq_address >> 16),
        .offset_high = (uint32_t)(blk_irq_address >> 32)
    };
    uintptr_t nvme_irq_address = image_base +
        (aether_nvme_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[AETHER_NVME_VECTOR] = (struct aether_idt_gate){
        .offset_low = (uint16_t)nvme_irq_address, .selector = 0x08u,
        .attributes = 0x8eu, .offset_middle = (uint16_t)(nvme_irq_address >> 16),
        .offset_high = (uint32_t)(nvme_irq_address >> 32)
    };
    uintptr_t xhci_irq_address = image_base +
        (aether_xhci_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[AETHER_XHCI_VECTOR] = (struct aether_idt_gate){
        .offset_low = (uint16_t)xhci_irq_address, .selector = 0x08u,
        .attributes = 0x8eu, .offset_middle = (uint16_t)(xhci_irq_address >> 16),
        .offset_high = (uint32_t)(xhci_irq_address >> 32)
    };

    uintptr_t syscall_address = image_base +
        (aether_syscall_link_address[0] - AETHER_KERNEL_LINK_BASE);
    idt[128].offset_low = (uint16_t)syscall_address;
    idt[128].selector = 0x08u;
    idt[128].ist = 0;
    idt[128].attributes = 0xeeu; /* present, DPL 3, 64-bit interrupt gate */
    idt[128].offset_middle = (uint16_t)(syscall_address >> 16);
    idt[128].offset_high = (uint32_t)(syscall_address >> 32);
    idt[128].reserved = 0;

    struct aether_idtr idtr = {
        .limit = (uint16_t)(sizeof(idt) - 1u),
        .base = (uintptr_t)idt,
    };
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}

/* All CPUs share the immutable kernel IDT after entering the scheduler. */
void aether_kernel_load_scheduler_idt(void) {
    struct aether_idtr idtr = {sizeof(idt) - 1u, (uintptr_t)idt};
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}
static void set_current_kernel_stack(uintptr_t stack) {
    uint32_t cpu = aether_smp_cpu_index();
    if (cpu == 0) tss.rsp0 = stack;
    else aether_smp_set_rsp0(cpu, stack);
}

uint64_t aether_exception_dispatch(struct aether_exception_frame *frame) {
    if ((frame->cs & 3u) == 3u) {
        aether_kernel_lock();
        if (aether_task_active()) {
            struct aether_exception_frame *next = aether_task_fault(frame);
            if (next && (next->cs & 3u) == 3u)
                set_current_kernel_stack(aether_task_kernel_stack_top());
            if (next) return (uint64_t)(uintptr_t)next; /* Lock released after stack switch. */
            aether_kernel_unlock();
            if (aether_smp_cpu_index() != 0) for (;;) __asm__ volatile("cli; hlt");
            aether_ring3_abort();
            __builtin_unreachable();
        }
        aether_kernel_unlock();
    }
    uint64_t cr2 = 0;
    if (frame->vector == 14u) {
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    }
    if ((frame->cs & 3u) == 3u && ring3_test_active) {
        if (frame->vector == 14u && ring3_guard_resume_rip != 0 &&
            frame->error_code == 4u && cr2 == ring3_guard_address &&
            frame->rip == ring3_guard_fault_rip) {
            ring3_guard_seen = 1;
            ring3_guard_error = frame->error_code;
            ring3_guard_cr2 = cr2;
            ring3_guard_rip = frame->rip;
            frame->rip = ring3_guard_resume_rip;
            ring3_guard_resume_rip = 0;
            return 0;
        }
        if (frame->vector == 14u && ring3_nx_resume_rip != 0 &&
            frame->error_code == 0x15u && cr2 == ring3_nx_address &&
            frame->rip == ring3_nx_fault_rip) {
            ring3_nx_seen = 1;
            ring3_nx_error = frame->error_code;
            ring3_nx_cr2 = cr2;
            ring3_nx_rip = frame->rip;
            frame->rip = ring3_nx_resume_rip;
            ring3_nx_resume_rip = 0;
            return 0;
        }
        ring3_fault_seen = frame->vector == 14u;
        ring3_fault_error = frame->error_code;
        ring3_fault_cr2 = cr2;
        ring3_fault_rip = frame->rip;
        ring3_fault_cs = frame->cs;
        ring3_fault_user_rsp = frame->user_rsp;
        ring3_fault_user_ss = frame->user_ss;
        ring3_test_active = 0;
        aether_vm_activate_kernel();
        aether_ring3_abort();
    }
    serial_puts("AETHER EXCEPTION vector=");
    serial_put_u64(frame->vector);
    serial_puts(" error=");
    serial_put_u64(frame->error_code);
    serial_puts(" rip=0x");
    serial_put_hex_u64(frame->rip);
    serial_puts(" cs=0x");
    serial_put_hex_u64(frame->cs);
    serial_puts(" rflags=0x");
    serial_put_hex_u64(frame->rflags);
    serial_puts("\n");
    serial_put_register("RAX", frame->rax);
    serial_put_register("RBX", frame->rbx);
    serial_put_register("RCX", frame->rcx);
    serial_put_register("RDX", frame->rdx);
    serial_put_register("RSI", frame->rsi);
    serial_put_register("RDI", frame->rdi);
    serial_put_register("RBP", frame->rbp);
    serial_puts("\n");
    serial_put_register("R8", frame->r8);
    serial_put_register("R9", frame->r9);
    serial_put_register("R10", frame->r10);
    serial_put_register("R11", frame->r11);
    serial_put_register("R12", frame->r12);
    serial_put_register("R13", frame->r13);
    serial_put_register("R14", frame->r14);
    serial_put_register("R15", frame->r15);
    serial_puts("\n");
    if (frame->vector == 14u) {
        serial_puts("CR2=0x");
        serial_put_hex_u64(cr2);
        serial_puts("\n");
    }
    if (frame->vector == 8u) {
        uintptr_t frame_address = (uintptr_t)frame;
        uintptr_t ist_bottom = (uintptr_t)aether_double_fault_stack_bottom;
        uintptr_t ist_top = (uintptr_t)aether_double_fault_stack_top;
        serial_puts("DOUBLE FAULT IST=");
        serial_puts(frame_address >= ist_bottom && frame_address < ist_top ? "ok\n" : "invalid\n");
    }
    for (;;) __asm__ volatile("cli; hlt");
}

#if AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4
void aether_blk_test_cache_hit(void) {
    static bool observed;
    if (!observed) {
        serial_puts("AETHER VIRTIO BLOCK PREFETCH CACHE HIT\n");
        observed = true;
    }
}
#endif

#if AETHER_TEST_VIRTIO_BLK == 4
void aether_blk_test_fallback(void) {
    serial_puts("AETHER VIRTIO BLOCK MSI-X FALLBACK PASS\n");
}
void aether_blk_test_prefetch_error(void) {
    serial_puts("AETHER VIRTIO BLOCK PREFETCH ERROR INJECTED\n");
}
#endif

uint64_t aether_interrupt_dispatch(struct aether_exception_frame *frame) {
    if (!frame) return 0;
    /* A spurious APIC interrupt has no in-service bit to acknowledge. */
    if (frame->vector == AETHER_LAPIC_SPURIOUS_VECTOR) return (uint64_t)(uintptr_t)frame;
    if (frame->vector == AETHER_VIRTIO_BLK_VECTOR) {
        static bool observed, wake_observed;
        bool completion = aether_virtio_blk_handle_irq();
        if (completion && !observed) {
            serial_puts("AETHER VirtIO block MSI-X completion observed\n");
            observed = true;
        }
        aether_lapic_eoi();
        bool woke = aether_task_storage_ready();
        if (completion && woke && !wake_observed) {
            serial_puts("AETHER storage task woken by MSI-X\n");
            wake_observed = true;
        }
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u)
            set_current_kernel_stack(aether_task_kernel_stack_top());
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == AETHER_NVME_VECTOR) {
        static bool observed, wake_observed;
        bool completion = aether_nvme_handle_irq();
        if (completion && !observed) {
            serial_puts("AETHER NVMe MSI-X completion observed\n");
            observed = true;
        }
        aether_lapic_eoi();
        bool woke = aether_task_storage_ready();
        if (completion && woke && !wake_observed) {
            serial_puts("AETHER NVMe storage task woken by MSI-X\n");
            wake_observed = true;
        }
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u)
            set_current_kernel_stack(aether_task_kernel_stack_top());
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == AETHER_VIRTIO_NET_VECTOR) {
        static bool observed;
        if (aether_virtio_net_handle_irq()) {
            if (!observed) {
                serial_puts("AETHER VirtIO network MSI-X RX observed\n");
                observed = true;
            }
            aether_task_net_input_ready();
        }
        aether_lapic_eoi();
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u)
            set_current_kernel_stack(aether_task_kernel_stack_top());
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == AETHER_XHCI_VECTOR) {
        static bool observed;
        bool handled = aether_xhci_handle_interrupt();
        aether_lapic_eoi();
        if (handled && !observed) {
            serial_puts("AETHER XHCI MSI-X event interrupt handled\n");
            observed = true;
        }
        return (uint64_t)(uintptr_t)frame;
    }
    if (frame->vector == 33u) {
        uint64_t input_owner = aether_task_graphics_input_owner();
        bool received = aether_keyboard_handle_irq(input_owner);
        if (received) aether_task_console_input_ready();
        if (aether_ioapic_active()) aether_lapic_eoi();
        else outb(0x20u, 0x20u);
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u) {
            set_current_kernel_stack(aether_task_kernel_stack_top());
        }
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == 36u) {
        bool received = aether_uart_handle_irq();
        if (received) aether_task_console_input_ready();
        if (aether_ioapic_active()) aether_lapic_eoi();
        else outb(0x20u, 0x20u);
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u) {
            set_current_kernel_stack(aether_task_kernel_stack_top());
        }
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == 44u) {
        uint64_t input_owner = aether_task_graphics_input_owner();
        (void)aether_mouse_handle_irq(input_owner);
        if (aether_ioapic_active()) aether_lapic_eoi();
        else {
            outb(0xa0u, 0x20u);
            outb(0x20u, 0x20u);
        }
        struct aether_exception_frame *next = aether_task_idle_wake(frame);
        if (!next) return 0;
        if (next != frame && (next->cs & 3u) == 3u) {
            set_current_kernel_stack(aether_task_kernel_stack_top());
        }
        return (uint64_t)(uintptr_t)next;
    }
    if (frame->vector == AETHER_LAPIC_TIMER_VECTOR) {
        if (aether_smp_cpu_index() == 0 && aether_xhci_ready())
            (void)dispatch_xhci_hid_input();
        aether_lapic_eoi();
    }
    else if (frame->vector == 32u) {
        if (aether_xhci_ready()) (void)dispatch_xhci_hid_input();
        outb(0x20u, 0x20u);
    }
    else return 0;
    struct aether_exception_frame *next = aether_task_timer_tick(frame);
    if (!next) return 0;
    if (next != frame && (next->cs & 3u) == 3u) {
        set_current_kernel_stack(aether_task_kernel_stack_top());
    }
    return (uint64_t)(uintptr_t)next;
}

static __attribute__((noreturn)) void kernel_halt(void) {
    for (;;) __asm__ volatile("cli; hlt");
}

#if AETHER_TEST_TLB == 1
/* Run with all schedulers online and the kernel lock held. */
static bool tlb_selftest(void) {
    const uint64_t first = UINT64_C(0x544c422d46495253);
    const uint64_t second = UINT64_C(0x544c422d5345434f);
    uintptr_t base = 0;
    uint64_t original = 0, replacement = aether_page_alloc();
    uint64_t before[AETHER_SMP_CPU_MAX];
    if (!replacement || !aether_vm_kernel_region_create(1, AETHER_VM_WRITE, &base) ||
        !aether_vm_kernel_region_translate(base, &original, 0)) return false;
    *(volatile uint64_t *)base = first;
    *(volatile uint64_t *)(uintptr_t)replacement = second;
    if (!aether_tlb_test_probe(base, first)) return false;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        before[cpu] = aether_tlb_test_flush_count(cpu);
    if (!aether_vm_test_replace_kernel_page(base, replacement) ||
        !aether_tlb_test_probe(base, second)) return false;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        if (aether_tlb_test_flush_count(cpu) <= before[cpu]) return false;
    if (!aether_vm_test_replace_kernel_page(base, original) ||
        !aether_vm_kernel_region_destroy(base) || !aether_page_free(replacement)) return false;

    /* Exercise a root simultaneously loaded on every CPU. The probe reads
       without flushing, so a stale user translation is observable. */
    struct aether_vm_space shared = {0};
    const uint64_t user = AETHER_VM_USER_BASE + AETHER_VM_PAGE_SIZE;
    uint64_t page_a = aether_page_alloc(), page_b = aether_page_alloc();
    if (!page_a || !page_b || !aether_vm_space_create(&shared) ||
        !aether_vm_space_region_add(&shared, user, 1, AETHER_VM_WRITE, 0, 0) ||
        !aether_vm_space_map_page(&shared, user, page_a, AETHER_VM_WRITE)) return false;
    *(volatile uint64_t *)(uintptr_t)page_a = first;
    *(volatile uint64_t *)(uintptr_t)page_b = second;
    if (!aether_tlb_test_switch_root(shared.root_physical) ||
        !aether_tlb_test_probe(user, first) || aether_vm_space_destroy(&shared)) return false;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        before[cpu] = aether_tlb_test_flush_count(cpu);
    if (!aether_vm_space_unmap_page(&shared, user) ||
        !aether_vm_space_map_page(&shared, user, page_b, AETHER_VM_WRITE) ||
        !aether_tlb_test_probe(user, second)) return false;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        if (aether_tlb_test_flush_count(cpu) <= before[cpu]) return false;
    /* Leave only the remote CPUs on the shared root. Destruction must still
       fail even though the calling CPU has switched back. */
    aether_tlb_test_restore_local_root();
    if (aether_vm_space_destroy(&shared)) return false;
    return aether_tlb_test_switch_root(0) && aether_vm_space_destroy(&shared) &&
        aether_page_free(page_a) && aether_page_free(page_b);
}
#endif

uint64_t aether_syscall_dispatch(struct aether_exception_frame *frame) {
    if (!frame || frame->vector != 128u || (frame->cs & 3u) != 3u) return 0;
    if (aether_task_active()) {
        struct aether_exception_frame *next = aether_task_dispatch(frame);
        if (next) {
#if AETHER_TEST_INPUT_BLOCK == 1
            if (frame->rax == AETHER_SYSCALL_CONSOLE_READ && next != frame)
                serial_puts("AETHER TEST INPUT TASK BLOCKED\n");
#endif
            if ((next->cs & 3u) == 3u) {
                set_current_kernel_stack(aether_task_kernel_stack_top());
            } else {
                set_current_kernel_stack((uintptr_t)kernel_stack_top);
            }
            return (uint64_t)(uintptr_t)next;
        }
        ring3_active_space = 0;
        ring3_test_active = 0;
        tss.rsp0 = (uintptr_t)kernel_stack_top;
        return 0;
    }
    if (!ring3_test_active || !ring3_active_space) return 0;
    ++ring3_syscall_count;
    if (frame->rax == AETHER_SYSCALL_ABI_VERSION_GET) {
        frame->rax = AETHER_SYSCALL_ABI_VERSION;
        return (uint64_t)(uintptr_t)frame;
    }
    if (frame->rax != AETHER_SYSCALL_CONSOLE_WRITE) {
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENOSYS;
        return (uint64_t)(uintptr_t)frame;
    }
    uint64_t address = frame->rdi;
    uint64_t length = frame->rsi;
    if (length > AETHER_SYSCALL_MAX_WRITE) {
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        return (uint64_t)(uintptr_t)frame;
    }
    if (length == 0) {
        frame->rax = 0;
        return (uint64_t)(uintptr_t)frame;
    }
    if (address < AETHER_VM_USER_BASE || address >= AETHER_VM_USER_LIMIT ||
        length > AETHER_VM_USER_LIMIT - address) {
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        return 0;
    }
    uint64_t end = address + length;
    for (uint64_t cursor = address; cursor < end;) {
        uint64_t flags = 0;
        if (!aether_vm_space_translate(ring3_active_space, cursor, 0, &flags) ||
            (flags & AETHER_VM_USER) == 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return (uint64_t)(uintptr_t)frame;
        }
        uint64_t next_page = (cursor & ~(AETHER_VM_PAGE_SIZE - 1u)) +
                             AETHER_VM_PAGE_SIZE;
        cursor = next_page < end ? next_page : end;
    }
    const volatile char *buffer = (const volatile char *)(uintptr_t)address;
    for (uint64_t i = 0; i < length; ++i) serial_putc(buffer[i]);
    frame->rax = length;
    return (uint64_t)(uintptr_t)frame;
}

static bool task_selftest(void) {
    if (!aether_task_prepare()) return false;
    ring3_active_space = aether_task_address_space();
    ring3_test_active = 1;
    tss.rsp0 = aether_task_kernel_stack_top();
    if (!aether_vm_space_activate(ring3_active_space)) {
        ring3_test_active = 0;
        ring3_active_space = 0;
        tss.rsp0 = (uintptr_t)kernel_stack_top;
        return false;
    }
    (void)aether_enter_ring3(aether_task_first_entry(),
                             aether_task_first_user_stack(),
                             UINT64_C(0xa37e00010002), 0x2u);
    aether_vm_activate_kernel();
    ring3_test_active = 0;
    ring3_active_space = 0;
    tss.rsp0 = (uintptr_t)kernel_stack_top;
    return aether_task_test_passed();
}

#if AETHER_TEST_AFS_MOUNT != 2 && (AETHER_TEST_VIRTIO_BLK == 0 || AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4)
static bool run_loaded_aex_tasks(bool verify_selftest) {
    ring3_active_space = aether_task_address_space();
    ring3_test_active = 0;
    tss.rsp0 = aether_task_kernel_stack_top();
    uint64_t entry = aether_task_first_entry();
    if (!aether_vm_space_activate(ring3_active_space)) {
        ring3_test_active = 0;
        ring3_active_space = 0;
        tss.rsp0 = (uintptr_t)kernel_stack_top;
        return false;
    }
    bool parallel = !verify_selftest && !AETHER_TEST_INPUT_BLOCK && aether_smp_cpu_count() > 1u;
    if (parallel && !aether_smp_scheduler_enable(true)) {
        if (!aether_smp_scheduler_enable(false)) kernel_halt();
        parallel = false;
        serial_puts("AETHER SMP scheduler unavailable; using bootstrap CPU\n");
    }
    if (parallel) {
        aether_kernel_lock();
        aether_tlb_enable(true);
#if AETHER_TEST_TLB == 1
        if (!tlb_selftest()) {
            serial_puts("AETHER TLB SELFTEST FAILED\n");
            kernel_halt();
        }
        serial_puts("AETHER TLB remote remap verified cpus=");
        serial_put_u64(aether_smp_cpu_count());
        serial_puts("\n");
#endif
        serial_puts("AETHER SMP scheduler enabled cpus=");
        serial_put_u64(aether_smp_cpu_count());
        serial_puts("\n");
        aether_kernel_unlock();
    }
    (void)aether_enter_ring3(entry,
                             aether_task_first_user_stack(), 0,
                             verify_selftest ? 0x2u : 0x202u);
    if (parallel) {
        aether_kernel_lock();
        aether_tlb_enable(false);
        aether_kernel_unlock();
        if (!aether_smp_scheduler_enable(false)) kernel_halt();
    }
    if (parallel) {
        serial_puts("AETHER SMP scheduler peak_running=");
        serial_put_u64(aether_task_peak_running());
        serial_puts(" user_cpu_mask=");
        serial_put_hex_u64(aether_task_user_cpu_mask());
        serial_puts(" remote_terminations=");
        serial_put_u64(aether_task_remote_terminations());
        serial_puts("\n");
    }
    aether_vm_activate_kernel();
    ring3_test_active = 0;
    ring3_active_space = 0;
    tss.rsp0 = (uintptr_t)kernel_stack_top;
    if (!verify_selftest) return aether_task_session_finished();
    bool passed = aether_task_executable_passed();
    if (!passed) {
        serial_puts("AEX task-create diagnostic=");
        serial_put_u64(aether_task_executable_diagnostic());
        serial_puts(" AEX exit=");
        serial_put_u64(aether_task_first_bad_exit());
        serial_puts("\n");
    }
    return passed;
}

#if AETHER_TEST_AFS_MOUNT == 1
static bool aex_task_selftest(void) {
    if (!aether_task_load_aex("smoke.aex") ||
        !aether_task_load_aex("spawn.aex") ||
        !aether_task_load_aex("fs.aex") || !aether_task_start_loaded())
        return false;
    /* This is a scheduler task, not the legacy CPL3 fault-recovery test. */
    return run_loaded_aex_tasks(true);
}
#endif
#endif

static bool ring3_selftest(void) {
    const uint64_t code_va = AETHER_VM_USER_BASE + 0x1000u;
    const uint64_t data_va = AETHER_VM_USER_BASE + 0x2000u;
    const uint64_t guard_va = AETHER_VM_USER_BASE + 0x3000u;
    const uint64_t stack_va = AETHER_VM_USER_BASE + 0x4000u;
    const uint64_t marker = UINT64_C(0xa37e5afe55aa0011);
    uint64_t code_page = aether_page_alloc();
    uint64_t data_page = aether_page_alloc();
    uint64_t stack_page = aether_page_alloc();
    struct aether_vm_space space = {0};
    bool valid = false;

    if (!code_page || !data_page || !stack_page ||
        !aether_vm_space_create(&space)) goto cleanup;
    size_t code_size = (size_t)(aether_user_test_end - aether_user_test_start);
    size_t supervisor_offset = (size_t)(aether_user_test_supervisor_load -
                                         aether_user_test_start);
    size_t guard_offset = (size_t)(aether_user_test_guard_load -
                                    aether_user_test_start);
    size_t resume_offset = (size_t)(aether_user_test_guard_resume -
                                     aether_user_test_start);
    size_t nx_offset = (size_t)(aether_user_test_nx_jump - aether_user_test_start);
    size_t nx_resume_offset = (size_t)(aether_user_test_nx_resume -
                                        aether_user_test_start);
    if (code_size > AETHER_VM_PAGE_SIZE ||
        supervisor_offset >= code_size ||
        guard_offset + 2u != resume_offset || resume_offset >= code_size ||
        nx_offset + 2u != nx_resume_offset || nx_resume_offset >= code_size)
        goto cleanup;
    for (size_t i = 0; i < code_size; ++i)
        ((uint8_t *)(uintptr_t)code_page)[i] = aether_user_test_start[i];

    if (!aether_vm_space_region_add(&space, code_va, 1,
                                    AETHER_VM_EXECUTE, 0, 0) ||
        !aether_vm_space_region_add(&space, data_va, 1,
                                    AETHER_VM_WRITE, 0, 0) ||
        !aether_vm_space_region_add(&space, stack_va, 1,
                                    AETHER_VM_WRITE, 1, 0) ||
        aether_vm_space_region_add(&space, guard_va, 1, 0, 0, 0) ||
        !aether_vm_space_map_page(&space, code_va, code_page,
                                  AETHER_VM_EXECUTE) ||
        !aether_vm_space_map_page(&space, data_va, data_page,
                                  AETHER_VM_WRITE) ||
        !aether_vm_space_map_page(&space, stack_va, stack_page,
                                  AETHER_VM_WRITE) ||
        aether_vm_space_translate(&space, guard_va, 0, 0)) goto cleanup;

    ring3_syscall_count = 0;
    ring3_fault_seen = 0;
    ring3_fault_error = ring3_fault_cr2 = ring3_fault_rip = 0;
    ring3_fault_cs = ring3_fault_user_rsp = ring3_fault_user_ss = 0;
    ring3_guard_seen = 0;
    ring3_guard_error = ring3_guard_cr2 = ring3_guard_rip = 0;
    ring3_guard_address = guard_va;
    ring3_guard_fault_rip = code_va + guard_offset;
    ring3_guard_resume_rip = code_va + resume_offset;
    ring3_nx_seen = 0;
    ring3_nx_error = ring3_nx_cr2 = ring3_nx_rip = 0;
    ring3_nx_address = data_va;
    /* An instruction-fetch #PF reports the NX target in RIP. */
    ring3_nx_fault_rip = data_va;
    ring3_nx_resume_rip = code_va + nx_resume_offset;
    ring3_active_space = &space;
    ring3_test_active = 1;
    tss.rsp0 = (uintptr_t)aether_ring3_stack_top;
    if (!aether_vm_space_activate(&space)) {
        ring3_test_active = 0;
        ring3_active_space = 0;
        tss.rsp0 = (uintptr_t)kernel_stack_top;
        goto cleanup;
    }
    (void)aether_enter_ring3(code_va, stack_va + AETHER_VM_PAGE_SIZE - 16u,
                             0, 0x2u);
    aether_vm_activate_kernel();
    tss.rsp0 = (uintptr_t)kernel_stack_top;
    ring3_test_active = 0;
    ring3_active_space = 0;

    valid = ring3_syscall_count == 5u && ring3_fault_seen &&
        ring3_fault_error == 5u && ring3_fault_cr2 == AETHER_KERNEL_LINK_BASE &&
        ring3_fault_rip == code_va + supervisor_offset &&
        (ring3_fault_cs & 3u) == 3u && ring3_fault_user_ss == 0x33u &&
        ring3_fault_user_rsp >= stack_va &&
        ring3_fault_user_rsp < stack_va + AETHER_VM_PAGE_SIZE &&
        ring3_guard_seen && ring3_guard_error == 4u &&
        ring3_guard_cr2 == guard_va &&
        ring3_guard_rip == code_va + guard_offset &&
        ring3_nx_seen && ring3_nx_error == 0x15u &&
        ring3_nx_cr2 == data_va && ring3_nx_rip == data_va &&
        *(volatile uint64_t *)(uintptr_t)data_page == marker;
    if (!valid) {
        serial_puts("CPL3 diag syscall="); serial_put_u64(ring3_syscall_count);
        serial_puts(" fault="); serial_put_u64(ring3_fault_seen);
        serial_puts(" error=0x"); serial_put_hex_u64(ring3_fault_error);
        serial_puts(" cr2=0x"); serial_put_hex_u64(ring3_fault_cr2);
        serial_puts(" rip=0x"); serial_put_hex_u64(ring3_fault_rip);
        serial_puts(" cs=0x"); serial_put_hex_u64(ring3_fault_cs);
        serial_puts(" rsp=0x"); serial_put_hex_u64(ring3_fault_user_rsp);
        serial_puts(" ss=0x"); serial_put_hex_u64(ring3_fault_user_ss);
        serial_puts(" data=0x");
        serial_put_hex_u64(*(volatile uint64_t *)(uintptr_t)data_page);
        serial_puts("\n");
    }

cleanup:
    ring3_test_active = 0;
    ring3_guard_resume_rip = 0;
    ring3_guard_fault_rip = 0;
    ring3_nx_resume_rip = 0;
    ring3_nx_fault_rip = 0;
    tss.rsp0 = (uintptr_t)kernel_stack_top;
    aether_vm_activate_kernel();
    if (space.root_physical && !aether_vm_space_destroy(&space)) valid = false;
    if (code_page && !aether_page_free(code_page)) valid = false;
    if (data_page && !aether_page_free(data_page)) valid = false;
    if (stack_page && !aether_page_free(stack_page)) valid = false;
    return valid;
}

static struct aether_boot_info *prepare_bios_boot_info(void) {
    volatile const uint16_t *map_count = (volatile const uint16_t *)(uintptr_t)0x4ff0u;
    uint16_t raw_count = *map_count;
    uint16_t count = raw_count & 0x7fffu;
    if (count > 64u) count = 64u;

    bios_boot_info.magic = AETHER_BOOT_INFO_MAGIC;
    bios_boot_info.version = AETHER_BOOT_INFO_VERSION;
    bios_boot_info.size = sizeof(bios_boot_info);
    bios_boot_info.firmware_type = AETHER_FIRMWARE_BIOS;
    bios_boot_info.memory_descriptor_version = 1u |
        ((raw_count & 0x8000u) != 0 ? 0x80000000u : 0u);
    bios_boot_info.memory_map_address = 0x5000u;
    bios_boot_info.memory_map_size = (uint64_t)count * 24u;
    bios_boot_info.memory_descriptor_size = 24u;
    bios_boot_info.kernel_address = (uintptr_t)_start;
    bios_boot_info.kernel_file_size = 0;
    bios_boot_info.kernel_memory_size = (uintptr_t)kernel_end - (uintptr_t)_start;
    volatile const uint32_t *vbe = (volatile const uint32_t *)(uintptr_t)0x4f80u;
    if (vbe[0] == 0x42455641u && vbe[2] <= 8192u && vbe[4] <= 8192u) {
        bios_boot_info.boot_device_flags |= AETHER_BOOT_HAS_VBE;
        bios_boot_info.framebuffer_address = vbe[1];
        bios_boot_info.framebuffer_pixels_per_scanline = vbe[2];
        bios_boot_info.framebuffer_width = vbe[3];
        bios_boot_info.framebuffer_height = vbe[4];
        bios_boot_info.framebuffer_pixel_format = vbe[5];
        bios_boot_info.framebuffer_size = (uint64_t)vbe[2] * vbe[4] * 4u;
    }
    volatile const uint32_t *gpt_marker = (volatile const uint32_t *)(uintptr_t)0x4fe0u;
    if (*gpt_marker == 0x53494241u) {
        volatile const uint8_t *source = (volatile const uint8_t *)(uintptr_t)0x4fc0u;
        uint8_t record[32];
        for (unsigned i=0; i<sizeof(record); ++i) record[i]=source[i];
        bios_boot_info.boot_device_flags |= AETHER_BOOT_HAS_DISK;
        /* An invalid record leaves a zero GUID, which cannot match a GPT disk. */
        (void)aether_bios_disk_guid(record, bios_boot_info.boot_disk_guid);
    }
    return &bios_boot_info;
}

static bool initialize_physical_memory(const struct aether_boot_info *boot_info) {
    if (!boot_info || (boot_info->firmware_type != AETHER_FIRMWARE_UEFI &&
                       boot_info->firmware_type != AETHER_FIRMWARE_BIOS)) {
        serial_puts("Physical page allocator: no usable boot memory map\n");
        return false;
    }
    if (boot_info->memory_map_size == 0) {
        serial_puts("Physical page allocator: BIOS E820 map unavailable\n");
        return false;
    }

    struct aether_memory_stats stats;
    if (!aether_memory_init(boot_info, &stats)) {
        if (boot_info->firmware_type == AETHER_FIRMWARE_BIOS) {
            serial_puts("BIOS E820 map incomplete or malformed; allocator disabled\n");
            return false;
        }
        serial_puts("AETHER MEMORY INIT FAILED\n");
        kernel_halt();
    }
    serial_puts("AETHER memory-map format version: ");
    serial_put_u64(AETHER_MEMORY_MAP_VERSION);
    serial_puts(" regions: ");
    serial_put_u64(stats.normalized_regions);
    serial_puts("\n");
    serial_puts("Physical pages managed: ");
    serial_put_u64(stats.managed_pages);
    serial_puts("\nPhysical pages free: ");
    serial_put_u64(stats.free_pages);
    serial_puts(" (MiB): ");
    serial_put_u64(((uint64_t)stats.free_pages * AETHER_PAGE_SIZE) /
                   (1024u * 1024u));
    serial_puts("\n");
    serial_puts("Physical pages free above 1 GiB: ");
    serial_put_u64(stats.free_pages_above_1g);
    serial_puts("\n");
    if (!aether_memory_selftest()) {
        serial_puts("AETHER MEMORY SELFTEST FAILED\n");
        kernel_halt();
    }
    serial_puts("Physical page allocator self-test: PASS\n");
    return true;
}

static void clear_screen(void) {
    aether_framebuffer_clear();
    for (size_t i = 0; i < VGA_WIDTH * VGA_HEIGHT; ++i) {
        vga[i] = COLOR | ' ';
    }
}

static void write_at(size_t row, size_t col, const char *s) {
    aether_framebuffer_write_at(row, col, s);
    size_t i = row * VGA_WIDTH + col;
    while (*s && i < VGA_WIDTH * VGA_HEIGHT) {
        vga[i++] = COLOR | (uint8_t)*s++;
    }
}

static void report_cpu(const struct aether_cpu_info *cpu) {
    if (cpu->brand[0]) {
        serial_puts("AETHER CPU brand="); serial_puts(cpu->brand); serial_puts("\n");
    }
    serial_puts("AETHER CPU family="); serial_put_u64(cpu->family);
    serial_puts(" model="); serial_put_u64(cpu->model);
    serial_puts(" stepping="); serial_put_u64(cpu->stepping);
    serial_puts(" features="); serial_put_hex_width(cpu->features, 8);
    serial_puts(" physical-bits="); serial_put_u64(cpu->physical_address_bits);
    serial_puts(" virtual-bits="); serial_put_u64(cpu->virtual_address_bits);
    serial_puts("\nAETHER CPU topology=");
    serial_puts(cpu->topology_source == AETHER_CPU_TOPOLOGY_AMD ? "amd" :
                cpu->topology_source == AETHER_CPU_TOPOLOGY_EXTENDED ? "extended" : "legacy");
    serial_puts(" apic="); serial_put_u64(cpu->apic_id);
    serial_puts(" threads-per-core="); serial_put_u64(cpu->threads_per_core);
    serial_puts(" logical-per-package="); serial_put_u64(cpu->logical_per_package);
    if (cpu->topology_source == AETHER_CPU_TOPOLOGY_AMD) {
        serial_puts(" node="); serial_put_u64(cpu->amd_node_id);
        serial_puts(" nodes-per-package="); serial_put_u64(cpu->amd_nodes_per_package);
    }
    serial_puts("\n");
}

void kernel_main(struct aether_boot_info *boot_info) {
    struct aether_cpu_info cpu;
    serial_init();
    if (!aether_cpu_current(&cpu) || !aether_cpu_supported(&cpu)) {
        serial_puts("AETHER CPU baseline unsupported\n");
        kernel_halt();
    }
    const char *vendor = cpu.vendor_id;
    report_cpu(&cpu);
    if (aether_rtc_init()) {
        serial_puts("AETHER RTC UTC=");
        serial_put_u64(aether_rtc_utc(0));
        serial_puts("\n");
    } else serial_puts("AETHER RTC unavailable\n");
    if (!aether_fpu_init_cpu()) {
        serial_puts("AETHER requires x87, FXSR, SSE and SSE2\n");
        kernel_halt();
    }
    aether_tls_init_cpu();
    serial_puts("AETHER FPU: x87/SSE2 context enabled\n");
    uint32_t pci_devices = aether_pci_scan();
    serial_puts("AETHER PCI inventory devices=");
    serial_put_u64(pci_devices);
    serial_puts(aether_pci_scan_truncated() ? " truncated\n" : " complete\n");
    for (uint32_t i = 0; i < pci_devices; ++i) {
        struct aether_pci_device device;
        if (!aether_pci_get(i, &device)) continue;
        serial_puts("PCI ");
        serial_put_hex_width(device.bus, 2);
        serial_putc(':');
        serial_put_hex_width(device.device, 2);
        serial_putc('.');
        serial_put_hex_width(device.function, 1);
        serial_puts(" id=");
        serial_put_hex_width(device.vendor_id, 4);
        serial_putc(':');
        serial_put_hex_width(device.device_id, 4);
        serial_puts(" class=");
        serial_put_hex_width(device.class_code, 2);
        serial_putc(':');
        serial_put_hex_width(device.subclass, 2);
        serial_puts("\n");
    }
    if (!boot_info) boot_info = prepare_bios_boot_info();
    if (boot_info && boot_info->magic == AETHER_BOOT_INFO_MAGIC &&
        boot_info->version == AETHER_BOOT_INFO_VERSION &&
        boot_info->size >= sizeof(*boot_info) &&
        boot_info->firmware_type == AETHER_FIRMWARE_UEFI &&
        (boot_info->boot_device_flags & AETHER_BOOT_HAS_ESP)) {
        aether_block_set_boot_esp(boot_info->boot_esp_guid);
        serial_puts("AETHER UEFI boot ESP identity bound\n");
    }
    if (boot_info && boot_info->magic == AETHER_BOOT_INFO_MAGIC &&
        boot_info->version == AETHER_BOOT_INFO_VERSION && boot_info->size >= sizeof(*boot_info) &&
        (boot_info->boot_device_flags & AETHER_BOOT_HAS_DISK)) {
        aether_block_set_boot_disk(boot_info->boot_disk_guid);
        serial_puts("AETHER BIOS boot disk identity bound\n");
    }
    aether_install_exceptions();

    serial_puts("AETHER OS BOOT OK\n");
    serial_puts("AetherKernel entered long mode.\n");
    serial_puts("Architecture: AMD64 / x86-64\n");
    if (boot_info && boot_info->magic == AETHER_BOOT_INFO_MAGIC &&
        boot_info->version == AETHER_BOOT_INFO_VERSION &&
        boot_info->size >= sizeof(*boot_info)) {
        if (boot_info->firmware_type == AETHER_FIRMWARE_UEFI)
            serial_puts("Firmware: UEFI\n");
        else if (boot_info->firmware_type == AETHER_FIRMWARE_BIOS)
            serial_puts("Firmware: BIOS\n");
        else
            serial_puts("Firmware: unknown\n");
    } else {
        serial_puts("Boot info: unavailable\n");
    }
    if (boot_info && boot_info->magic == AETHER_BOOT_INFO_MAGIC &&
        boot_info->version == AETHER_BOOT_INFO_VERSION &&
        boot_info->size >= sizeof(*boot_info) &&
        boot_info->firmware_type == AETHER_FIRMWARE_UEFI &&
        (boot_info->boot_trial_flags & AETHER_BOOT_TRIAL_ACTIVE) &&
        boot_info->boot_trial_slot < 2u && boot_info->boot_trial_generation != 0 &&
        boot_info->boot_trial_sequence != 0) {
        serial_puts("AETHER UEFI signed trial handoff slot=");
        serial_put_u64(boot_info->boot_trial_slot);
        serial_puts(" sequence=");
        serial_put_u64(boot_info->boot_trial_sequence);
        serial_puts(" generation=");
        serial_put_u64(boot_info->boot_trial_generation);
        serial_puts(" runtime=0x");
        serial_put_hex_u64(boot_info->efi_runtime_services);
        serial_puts("\n");
    }
    if (initialize_physical_memory(boot_info)) {
        /* UEFI chooses the physical load base; section lengths remain fixed
           by the linked image and are added to that runtime base. */
        const uint64_t kernel_base = boot_info->kernel_address;
        const uint64_t text_size = (uintptr_t)__kernel_text_end -
                                   (uintptr_t)__kernel_text_start;
        const uint64_t rodata_size = (uintptr_t)__kernel_rodata_end -
                                     (uintptr_t)__kernel_rodata_start;
        const uint64_t data_size = (uintptr_t)__kernel_data_end -
                                   (uintptr_t)__kernel_data_start;
        struct aether_vm_kernel_layout layout = {
            .text_start = kernel_base,
            .text_end = kernel_base + text_size,
            .rodata_start = kernel_base + text_size,
            .rodata_end = kernel_base + text_size + rodata_size,
            .data_start = kernel_base + text_size + rodata_size,
            .data_end = kernel_base + text_size + rodata_size + data_size,
        };
        if (!aether_vm_init(boot_info, boot_info->kernel_address,
                            (uintptr_t)kernel_end - (uintptr_t)_start,
                            &layout)) {
            serial_puts("Virtual memory: NX or memory-map prerequisites unavailable\n");
        } else {
            report_xhci_controller();
            if (aether_hda_init()) {
                uint32_t id=aether_hda_codec_id();
                serial_puts("AETHER HDA codec address=");
                serial_put_u64(aether_hda_codec_address());
                serial_puts(" id=");
                serial_put_hex_width(id>>16,4);
                serial_putc(':');
                serial_put_hex_width(id,4);
                serial_puts(" discovery=PASS groups=");
                serial_put_u64(aether_hda_audio_function_group_count());
                serial_puts(" widgets=");
                serial_put_u64(aether_hda_widget_count());
                serial_puts(" outputs=");
                serial_put_u64(aether_hda_output_converter_count());
                serial_puts(" pins=");
                serial_put_u64(aether_hda_pin_complex_count());
                serial_puts(" path=");
                serial_puts(aether_hda_output_path_found()?"PASS":"NONE");
                if (aether_hda_output_path_found()) {
                    serial_puts(" dac="); serial_put_u64(aether_hda_output_dac_node());
                    serial_puts(" pin="); serial_put_u64(aether_hda_output_pin_node());
                    serial_puts(" length="); serial_put_u64(aether_hda_output_path_length());
                    serial_puts(" route=");
                    serial_puts(aether_hda_output_route_programmed()?"PASS":"FAIL");
                    serial_puts(" format=");
                    serial_puts(aether_hda_converter_format_configured()?"PASS":"FAIL");
                    serial_puts(" fmt=");
                    serial_put_hex_width(aether_hda_converter_format(),4);
                    serial_puts(" pin_enable=");
                    serial_puts(aether_hda_output_pin_enabled()?"PASS":"FAIL");
                }
                serial_putc('\n');
#if AETHER_TEST_HDA == 1
                if (!aether_hda_output_path_found() || !aether_hda_output_route_programmed() ||
                    !aether_hda_converter_format_configured() ||
                    !aether_hda_output_pin_enabled()) {
                    serial_puts("AETHER HDA output route setup missing\n");
                    kernel_halt();
                }
                if (!aether_hda_test_playback()) {
                    uint16_t gcap=0,control=0;
                    uint32_t position=0;
                    uint8_t stream_status=0;
                    aether_hda_test_stream_debug(&gcap,&position,&control,&stream_status);
                    serial_puts("AETHER HDA DMA playback failed: ");
                    serial_puts(aether_hda_error());
                    serial_puts(" gcap="); serial_put_hex_width(gcap,4);
                    serial_puts(" ctl="); serial_put_hex_width(control,4);
                    serial_puts(" sts="); serial_put_hex_width(stream_status,2);
                    serial_puts(" lpib="); serial_put_hex_width(position,8);
                    serial_puts("\n");
                    kernel_halt();
                }
                serial_puts("AETHER HDA DMA progress=PASS\n");
#endif
            }
#if AETHER_TEST_HDA == 1
            else {
                serial_puts("AETHER HDA discovery failed: ");
                serial_puts(aether_hda_error()); serial_puts("\n");
                kernel_halt();
            }
#endif
            if (aether_framebuffer_init(boot_info)) {
                serial_puts(boot_info->firmware_type == AETHER_FIRMWARE_BIOS ?
                            "AETHER VBE framebuffer handoff: PASS " : "AETHER GOP framebuffer handoff: PASS ");
                serial_put_u64(boot_info->framebuffer_width);
                serial_putc('x');
                serial_put_u64(boot_info->framebuffer_height);
                serial_puts(" stride=");
                serial_put_u64(boot_info->framebuffer_pixels_per_scanline);
                serial_puts(boot_info->framebuffer_pixel_format ==
                            AETHER_FRAMEBUFFER_PIXEL_RGBX8 ? " RGBX8\n" : " BGRX8\n");
            } else if (boot_info->firmware_type == AETHER_FIRMWARE_UEFI &&
                       boot_info->framebuffer_address != 0) {
                serial_puts("UEFI GOP framebuffer metadata rejected; continuing on serial\n");
            }
            if (aether_acpi_init(boot_info)) {
                const struct aether_acpi_topology *acpi = aether_acpi_topology();
                serial_puts("AETHER ACPI MADT CPUs="); serial_put_u64(acpi->cpu_count);
                serial_puts(" IOAPICs="); serial_put_u64(acpi->ioapic_count);
                serial_puts(" overrides="); serial_put_u64(acpi->override_count);
                serial_puts(" LAPIC=");
                serial_put_hex_width((uint32_t)(acpi->lapic_address >> 32), 8);
                serial_put_hex_width((uint32_t)acpi->lapic_address, 8);
                if (acpi->reset_supported) {
                    serial_puts(" RESET=");
                    serial_put_hex_width((uint32_t)acpi->reset_address, 4);
                    serial_puts("/");
                    serial_put_hex_width(acpi->reset_value, 2);
                } else serial_puts(" RESET=8042-fallback");
                if (acpi->shutdown_supported) {
                    serial_puts(" S5=");
                    serial_put_hex_width(acpi->s5_type_a, 2);
                    serial_puts("/");
                    serial_put_hex_width(acpi->s5_type_b, 2);
                    if (acpi->shutdown_hw_reduced) {
                        serial_puts(" SLEEP=IO:");
                        serial_put_hex_width((uint32_t)acpi->sleep_control_address, 4);
                    } else {
                        serial_puts(" PM1=");
                        serial_put_hex_width((uint32_t)acpi->pm1a_control_address, 4);
                        serial_puts("/");
                        serial_put_hex_width((uint32_t)acpi->pm1b_control_address, 4);
                    }
                } else {
                    serial_puts(" S5=unavailable DSDT=");
                    serial_put_hex_width((uint32_t)(acpi->dsdt_address >> 32), 8);
                    serial_put_hex_width((uint32_t)acpi->dsdt_address, 8);
                    serial_puts(" PM1=");
                    serial_put_hex_width((uint32_t)acpi->pm1a_control_address, 4);
                    serial_puts("/");
                    serial_put_hex_width((uint32_t)acpi->pm1b_control_address, 4);
                }
                serial_puts("\n");
            } else serial_puts("AETHER ACPI topology unavailable or invalid\n");
            aether_memory_enable_zeroing();
            if (!aether_memory_zeroing_selftest()) {
                serial_puts("AETHER PAGE ZEROING SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Physical page zeroing self-test: PASS\n");
            if (!aether_vm_selftest()) {
                serial_puts("AETHER VM SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Virtual memory self-test: PASS\n");
            if (!aether_vm_space_selftest()) {
                serial_puts("AETHER ADDRESS-SPACE SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Address-space isolation self-test: PASS\n");
            if (!aether_vm_kernel_region_selftest()) {
                serial_puts("AETHER KERNEL REGION/NX SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Kernel NX and region lifecycle self-test: PASS\n");
            if (!aether_heap_init() || !aether_heap_selftest()) {
                serial_puts("AETHER KERNEL HEAP SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Kernel heap self-test: PASS\n");
            const struct aether_acpi_topology *smp_topology = aether_acpi_topology();
            if (!AETHER_FORCE_PIC && smp_topology)
                (void)aether_lapic_timer_init(smp_topology->lapic_address);
            if (aether_xhci_ready()) {
                if (aether_lapic_timer_active() &&
                    aether_xhci_enable_interrupts(aether_lapic_id(),
                                                  AETHER_XHCI_VECTOR))
                    serial_puts("AETHER XHCI MSI-X event interrupts enabled\n");
                else
                    serial_puts("AETHER XHCI timer polling fallback active\n");
            }
            if (!AETHER_FORCE_PIC && smp_topology && smp_topology->cpu_count > 1u &&
                aether_lapic_timer_init(smp_topology->lapic_address)) {
                struct aether_smp_result smp = aether_smp_start(boot_info, smp_topology);
                for (uint32_t i = 0; i < smp_topology->cpu_count; ++i) {
                    uint32_t id;
                    uint64_t stack, cr3, ticks, ist;
                    if (!aether_smp_cpu_observed(i, &id, &stack, &cr3, &ticks, &ist)) continue;
                    serial_puts("AETHER SMP AP id="); serial_put_u64(id);
                    serial_puts(" stack="); serial_put_hex_u64(stack);
                    serial_puts(" cr3="); serial_put_hex_u64(cr3);
                    serial_puts(" ticks="); serial_put_u64(ticks);
                    serial_puts(" ist="); serial_put_hex_u64(ist); serial_puts("\n");
                }
                serial_puts("AETHER SMP online="); serial_put_u64(smp.online);
                serial_puts(" attempted="); serial_put_u64(smp.attempted);
                serial_puts(" failed="); serial_put_u64(smp.failed);
                serial_puts(" unsupported="); serial_put_u64(smp.unsupported);
                serial_puts(" work_verified="); serial_put_u64(smp.work_verified);
                serial_puts(" work_failed="); serial_put_u64(smp.work_failed);
                serial_puts(smp.trampoline_ready ? " trampoline=ready\n" : " trampoline=unavailable\n");
            }
            uint32_t compositor_selftest_error = aether_compositor_selftest();
            if (compositor_selftest_error != 0) {
                serial_puts("AETHER 2D COMPOSITOR SELFTEST FAILED\n");
                serial_puts("AETHER 2D COMPOSITOR SELFTEST CODE=");
                serial_put_u64(compositor_selftest_error);
                serial_puts("\n");
                kernel_halt();
            }
            serial_puts("2D compositor clipping and alpha self-test: PASS\n");
            if (!aether_net_packet_test()) {
                serial_puts("AETHER NETWORK PACKET SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Ethernet II and IPv4 packet validation self-test: PASS\n");
            if (!aether_ipv6_packet_test()) {
                serial_puts("AETHER IPV6 PACKET SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("IPv6 packet validation self-test: PASS\n");
#if AETHER_TEST_VIRTIO_NET == 4
            if (!aether_virtio_net_init() || !aether_virtio_net_msix_rejected_test()) {
                serial_puts("AETHER VIRTIO NET FALLBACK FAILED\n");
                kernel_halt();
            }
            serial_puts("AETHER VIRTIO NET FALLBACK PASS\n");
#elif AETHER_TEST_VIRTIO_NET == 2 || AETHER_TEST_VIRTIO_NET == 3
            if (!aether_virtio_net_init() || !aether_virtio_net_recovery_test()) {
                serial_puts("AETHER VIRTIO NET RECOVERY FAILED\n");
                kernel_halt();
            }
            serial_puts("AETHER VIRTIO NET RECOVERY PASS\n");
#elif AETHER_TEST_VIRTIO_NET == 1
            if (!aether_virtio_net_init()) {
                serial_puts("AETHER VIRTIO NET INIT FAILED\n");
                kernel_halt();
            }
            serial_puts("AETHER VIRTIO NET RX READY\n");
            if (!aether_virtio_net_test()) {
                serial_puts("AETHER VIRTIO NET RX/TX TEST FAILED\n");
                kernel_halt();
            }
            serial_puts("VirtIO network RX/TX integration test: PASS\n");
#else
            if (aether_virtio_net_init()) {
                uint8_t mac[6];
                if (aether_virtio_net_mac(mac)) {
                    serial_puts("VirtIO network interface ready: ");
                    for (uint32_t i = 0; i < 6u; ++i) {
                        if (i != 0) serial_putc(':');
                        serial_put_hex_width(mac[i], 2);
                    }
                    serial_puts("\n");
                }
            }
#endif
            if (!ring3_selftest()) {
                serial_puts("AETHER RING-3 SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS\n");
            if (!task_selftest()) {
                serial_puts("AETHER TASK/IPC SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("Cooperative task switching and isolated IPC self-test: PASS\n");
#if AETHER_TEST_AFS_MOUNT == 1 || AETHER_TEST_AFS_MOUNT == 2
            if (!aether_block_init()) {
                serial_puts("AETHER AFS TEST BLOCK DEVICE INIT FAILED\n");
                kernel_halt();
            }
#if AETHER_TEST_AFS_MOUNT == 1
            if (!aether_afs_mount()) {
                serial_puts("AETHER AFS MOUNT FAILED\n");
                kernel_halt();
            }
            serial_puts("AFS v1 mount and journal recovery: PASS\n");
            if (!aether_afs_file_selftest()) {
                serial_puts("AETHER AFS FILE LOOKUP/READ FAILED\n");
                kernel_halt();
            }
            serial_puts("AFS file lookup/read self-test: PASS\n");
            if (!aex_task_selftest()) {
                serial_puts("AETHER AEX LOAD/EXECUTE SELFTEST FAILED\n");
                kernel_halt();
            }
            serial_puts("AEX AFS ring-3 load/exit self-test: PASS\n");
            serial_puts("AEX multi-child status, wait, and cleanup: PASS\n");
            serial_puts("AEX ring-3 AFS scoped-capability syscalls: PASS\n");
            if (aether_task_load_aex("broken.aex")) {
                serial_puts("AETHER AEX ACCEPTED A DAMAGED IMAGE\n");
                kernel_halt();
            }
            serial_puts("AEX damaged-image rejection: PASS\n");
            static const uint8_t written_payload[] = "AFS journal write survived reboot";
            struct aether_afs_file written_file;
            uint8_t written_output[sizeof(written_payload)];
            uint32_t written_size = 0;
            if (!aether_afs_file_write("written.txt", written_payload,
                                       sizeof(written_payload)) ||
                !aether_afs_file_lookup("written.txt", &written_file) ||
                !aether_afs_file_read(&written_file, 0, written_output,
                                      sizeof(written_output), &written_size) ||
                written_size != sizeof(written_payload)) {
                serial_puts("AETHER AFS JOURNAL WRITE TEST FAILED\n");
                kernel_halt();
            }
            for (uint32_t i = 0; i < sizeof(written_payload); ++i)
                if (written_output[i] != written_payload[i]) {
                    serial_puts("AETHER AFS JOURNAL WRITE DATA MISMATCH\n");
                    kernel_halt();
                }
            serial_puts("AFS journal file write/read self-test: PASS\n");
#else
            if (aether_afs_mount()) {
                serial_puts("AETHER AFS CORRUPTION WAS ACCEPTED\n");
                kernel_halt();
            }
            serial_puts("AFS corrupt-image rejection: PASS\n");
#endif
#endif
#if AETHER_TEST_VIRTIO_BLK == 1 || AETHER_TEST_VIRTIO_BLK == 2
            if (!aether_virtio_blk_init()) {
                serial_puts("AETHER VIRTIO BLK INIT FAILED\n");
                kernel_halt();
            }
            serial_puts("VirtIO block capacity sectors: ");
            serial_put_u64(aether_virtio_blk_sector_count());
            serial_puts("\n");
            if (!aether_virtio_blk_test()) {
                serial_puts("AETHER VIRTIO BLOCK I/O TEST FAILED\n");
                kernel_halt();
            }
            serial_puts("VirtIO block sector read/write self-test: PASS\n");
#if AETHER_TEST_VIRTIO_BLK == 2
            if (!aether_virtio_blk_recovery_test()) {
                serial_puts("AETHER VIRTIO BLOCK RECOVERY FAILED\n");
                kernel_halt();
            }
            serial_puts("AETHER VIRTIO BLOCK RECOVERY PASS\n");
#endif
#endif
#if AETHER_TEST_AFS_MOUNT == 0 && (AETHER_TEST_VIRTIO_BLK == 0 || AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4)
            bool block_ready = aether_block_init();
            if (!block_ready && aether_block_layout_rejected()) {
                serial_puts("AETHER block volume layout rejected\n");
            } else if (!block_ready && aether_nvme_error()[0]) {
                serial_puts("AETHER NVMe initialization failed: ");
                serial_puts(aether_nvme_error()); serial_puts("\n");
            }
            if (block_ready && aether_nvme_sector_count()) {
                serial_puts("AETHER NVMe model: "); serial_puts(aether_nvme_model());
                serial_puts(" LBA bytes="); serial_put_u64(aether_nvme_lba_size());
                serial_puts(" sectors="); serial_put_u64(aether_nvme_sector_count());
                serial_puts("\n");
                serial_puts("AETHER NVMe completion: ");
                serial_puts(aether_nvme_irq_active() ? "MSI-X\n" : "polling\n");
            } else if (block_ready)
                serial_puts(aether_virtio_blk_modern() ? "VirtIO block transport: PCI modern\n" :
                                                       "VirtIO block transport: PCI legacy\n");
            if (block_ready && aether_virtio_blk_high_mmio())
                serial_puts("VirtIO block MMIO: above 4 GiB\n");
            if (!block_ready) {
                serial_puts("AETHER AFS user session skipped: no supported block device\n");
            } else if (!aether_afs_mount()) {
                serial_puts("AETHER AFS user session skipped: volume did not mount\n");
            } else if (!aether_task_load_aex("init.aex")) {
                serial_puts("AETHER AFS user session skipped: init.aex unavailable\n");
            } else if (!aether_task_start_loaded()) {
                serial_puts("AETHER AFS user session could not start\n");
                kernel_halt();
            } else {
                aether_framebuffer_console_start();
                enum aether_ioapic_result routes = timer_init();
                if (routes == AETHER_IOAPIC_RESTORE_FAILED) {
                    serial_puts("AETHER I/O APIC rollback failed\n");
                    kernel_halt();
                }
                serial_puts(routes == AETHER_IOAPIC_READY ?
                    "AETHER external interrupts: I/O APIC\n" :
                    "AETHER external interrupts: PIC fallback\n");
                if (aether_lapic_timer_active()) {
                    serial_puts("AETHER timer: LAPIC periodic count=");
                    serial_put_u64(aether_lapic_timer_period());
                    serial_puts("\n");
                } else serial_puts("AETHER timer: PIT fallback\n");
                aether_task_set_user_interrupts(true);
#if AETHER_TEST_INPUT_BLOCK == 1
                aether_task_set_preemption(false);
#else
                aether_task_set_preemption(true);
#endif
                serial_puts("AETHER AFS user session started\n");
                if (!run_loaded_aex_tasks(false)) {
                    serial_puts("AETHER AFS user session cleanup failed\n");
                    kernel_halt();
                }
                serial_puts("AETHER UART IRQ4 bytes=");
                serial_put_u64(aether_uart_rx_byte_count());
                serial_puts("\n");
                serial_puts("AETHER PS2 IRQ1 keys=");
                serial_put_u64(aether_keyboard_key_count());
                serial_puts("\n");
                serial_puts("AETHER PS2 IRQ12 packets=");
                serial_put_u64(aether_mouse_packet_count());
                serial_puts("\n");
                serial_puts("AETHER IPC blocking receives=");
                serial_put_u64(aether_task_ipc_block_count());
                serial_puts(" wakes=");
                serial_put_u64(aether_task_ipc_wake_count());
                serial_puts("\n");
                serial_puts("AETHER AFS user session ended\n");
            }
#endif
            serial_puts("Virtual memory: kernel-owned 0..4 GiB identity map\n");
        }
    }
    serial_puts("CPU vendor: ");
    serial_puts(vendor);
    serial_puts("\n");

#if AETHER_TEST_EXCEPTION == 1
    serial_puts("AETHER EXCEPTION TEST: executing UD2\n");
    __asm__ volatile("ud2" ::: "memory");
#elif AETHER_TEST_EXCEPTION == 2
    serial_puts("AETHER EXCEPTION TEST: triggering divide error\n");
    __asm__ volatile("movl $1, %%eax; xorl %%edx, %%edx; divl %%ecx"
                     : : "c"(0u) : "rax", "rdx", "memory");
#elif AETHER_TEST_EXCEPTION == 3
    serial_puts("AETHER EXCEPTION TEST: triggering page fault\n");
    __asm__ volatile("movabsq $0x0000008000000000, %%rax; movq (%%rax), %%rax"
                     : : : "rax", "memory");
#elif AETHER_TEST_EXCEPTION == 4
    serial_puts("AETHER EXCEPTION TEST: forcing double fault through absent #PF gate\n");
    idt[14].attributes = 0;
    __asm__ volatile("movabsq $0x0000008000000000, %%rax; movq (%%rax), %%rax"
                     : : : "rax", "memory");
#elif AETHER_TEST_EXCEPTION == 5
    {
        const uint64_t test_virtual = UINT64_C(0x3f000000);
        uint64_t test_physical = aether_page_alloc();
        if (test_physical == 0 || !aether_vm_unmap_page(test_virtual) ||
            !aether_vm_map_page(test_virtual, test_physical, 0)) {
            serial_puts("AETHER VM protection test setup failed\n");
            kernel_halt();
        }
        *(volatile uint8_t *)(uintptr_t)test_physical = 0x42u;
        serial_puts("AETHER EXCEPTION TEST: writing a read-only 4 KiB page\n");
        *(volatile uint8_t *)(uintptr_t)test_virtual = 0x99u;
    }
#endif

    clear_screen();
    write_at(2, 4, "AETHER OS  |  DEVELOPMENT BUILD 0.1.0");
    write_at(4, 4, "Aether Kernel entered long mode successfully.");
    write_at(6, 4, "Architecture: AMD64 / x86-64");
    write_at(7, 4, "CPU vendor:");
    write_at(7, 16, vendor);
    write_at(9, 4, boot_info && boot_info->firmware_type == AETHER_FIRMWARE_UEFI ?
             "Boot path: UEFI GOP -> 64-bit kernel" :
             "Boot path: BIOS -> 64-bit kernel");
    write_at(11, 4, "This is an original freestanding kernel milestone.");
    write_at(13, 4, "Next: input, services, and system drivers.");
    if (aether_framebuffer_ready())
        serial_puts("AETHER GOP boot console rendered\n");
    if (boot_info && boot_info->firmware_type == AETHER_FIRMWARE_UEFI &&
        (boot_info->boot_trial_flags & AETHER_BOOT_TRIAL_ACTIVE)) {
        if (aether_efi_trial_acknowledge(boot_info)) {
            serial_puts("AETHER UEFI signed trial health acknowledgement stored\n");
        } else {
            serial_puts("AETHER UEFI signed trial health acknowledgement unavailable\n");
        }
    }
    for (;;) {
        __asm__ volatile("hlt");
    }
}
