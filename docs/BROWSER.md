# AETHER Web

AETHER Web is a native graphical document browser. It parses HTML, applies a
bounded subset of CSS, lays out text and draws it through the AETHER compositor.
It can open AFS root files and retrieve HTTP documents over the IPv6 network
service. The browser and renderer are project code.

## Build and start

For a ready-to-use development volume, run `make desktop-image`. This builds
the UEFI boot image and writes `build/AETHER-desktop.afs` with the shell,
compositor, browser, network service, desktop applications and two example documents. The image
builder refuses existing outputs by default. The Make target replaces its
generated image in `build/`. Use `python3 scripts/build-desktop-image.py
--output /path/to/new.afs` for a separate volume.

With QEMU and OVMF installed, copy the OVMF variable store to
`build/desktop-vars.fd` and set `OVMF_CODE` to the absolute path of the
firmware code file. Then start the development system with

```sh
qemu-system-x86_64 -machine q35 -cpu EPYC-v4 -smp 2 -m 256M \
  -drive "if=pflash,unit=0,format=raw,readonly=on,file=$OVMF_CODE" \
  -drive if=pflash,unit=1,format=raw,file=build/desktop-vars.fd \
  -drive format=raw,snapshot=on,file=build/AETHER-UEFI.img,if=ide \
  -drive if=none,id=afs0,format=raw,snapshot=on,file=build/AETHER-desktop.afs \
  -device virtio-blk-pci,drive=afs0,disable-modern=on \
  -device virtio-net-pci,disable-modern=on \
  -serial stdio -monitor none
```

The example documents work without a network peer. Internet access also
requires a configured network backend and an IPv6 router advertising DNS.
The snapshots keep guest writes out of the source images.

Build the browser and the network service with

```sh
./scripts/build-browser.sh build/browser.aex
./scripts/build-network-service.sh build/network.aex
./scripts/build-aex-c.sh userspace/compositor_service.c build/compositor.aex compositor
```

Install these images in the AFS root as `browser`, `network` and
`compositor`. Add `compositor` to `services.cfg` and use the standard
`init.aex` built from `examples/init.S`. The UEFI GOP desktop is required
for the graphical window. At the shell, run `browse`. The browser opens
`index.html` when present and otherwise shows its built-in home page.

The shell grants the browser read access to the AFS root and permission to
execute the named `network` image with the network right. The network service
starts on the first HTTP request and is stopped and reaped when the browser
closes. The device currently has a single shared receive queue, so do not run
a second raw-network service against the same interface. IPv6 addressing and
router discovery require a compatible network and an initialized VirtIO-net
device.

## Controls

- `g` opens the address field. Enter submits and Escape cancels.
- Enter an AFS root filename, `file:index.html`, an `http://` URL or an
  `https://` URL.
- Click a link to follow it. Local links use root filenames. HTTP links support
  absolute, scheme-relative and relative references, query strings and fragments.
- `b` goes back, `f` goes forward, and `r` reloads.
- `j` and `k` scroll one line. `d` and `u` scroll one page.
- Tab moves between visible form controls. Type in a text field and use
  the arrow, Home, End, Backspace or Delete keys to edit it.
- Space toggles a checkbox or activates a submit button. Enter submits a
  form from a text field or submit button. Escape leaves the focused control.
- Use the arrow keys in a single-selection list to choose an option; disabled
  options are skipped.
- In a multiple-selection list, use arrows to move the active option and Space
  to toggle it. The leading `+` or `-` shows whether that option is selected.
- `q` closes the browser when no form control is focused.

HTTP supports hostnames resolved through the system's advertised IPv6 DNS
servers and bracketed IPv6 literals, with an optional port. GET navigation
follows HTTP 301, 302, 303, 307 and 308 responses, resolving relative
`Location` values and preserving a fragment when the redirect omits one. A
navigation stops after five redirects. The default ports
are 80 for HTTP and 443 for HTTPS. HTTPS currently accepts DNS names only.
It requires a supported `tls-roots.atb` file in AFS, a valid system clock and
the kernel random source. See [TLS protocol components](TLS_PROTOCOL.md) for
the restricted certificate profile and provisioning instructions. HTTPS fails
closed when authentication fails. No public roots are installed by default.
HTTP authentication and compressed responses are not implemented. Use HTTP
only for content that does not require confidentiality or
authenticated origin.

## Rendering scope

The document parser separates elements and text, decodes a small set of named
and numeric character references, and skips script content. Supported elements
include headings, paragraphs, divisions, spans, links, line breaks, ordered
lists with decimal markers, unordered lists with bullet markers, preformatted
text, bold and italic text, and explicit or implicit form labels. Ordered
lists support bounded signed `start` and per-item `value` attributes; invalid
or out-of-range values are ignored.
The `reversed` attribute and ordered-list `type` values `1`, `a`, `A`, `i` and
`I` are supported. Roman markers are used for ordinals 1 through 3999;
unsupported ordinals fall back to decimal. Forms support text and search
inputs, checkboxes, radio groups, single- and multiple-selection lists, hidden inputs and
submit buttons. A list uses the first enabled option unless an option has
`selected`; arrow keys wrap across enabled options. Option values come from
`value` when present or collapsed option text otherwise. GET submissions
include only the selected option and omit a disabled selection. In a `multiple`
list, arrow keys move the active option and Space toggles that option; each
selected value is sent as a repeated name/value pair in option order. Disabled
options cannot be selected. A required multiple list needs at least one
selected nonempty value. `<textarea>` uses its initial child text as the value,
supports multiline insertion and deletion, Home/End and vertical cursor
movement, and renders a two-line viewport. Its stored value is bounded to 127
bytes. GET submission normalizes line feeds to CRLF before percent encoding.
Radio choices are
mutually exclusive by form and exact name; arrow keys move within a group, and
the selected value is the only radio value sent. GET submissions encode names
and values as UTF-8 form data, omit disabled and unchecked controls, and
validate required text fields and checkboxes. A form may contain up to 32
supported controls per document. Individual values are limited to 127 bytes
and the resulting address must fit the browser URL limit.

Explicit `label[for]` and implicit labels wrapped around a supported control
associate their text with that control. Clicking label text focuses a text
field or activates its checkbox, radio button or list using the same bounded
control path as clicking the control itself.

POST, password inputs, external form ownership and other HTML form features
remain open. Local AFS documents can be opened
with a query string. The file reader ignores that query when selecting the
file. Images, scripting and a full
HTML tree-construction algorithm remain open.

The CSS subset accepts simple element, class and ID selectors, inline styles,
color, font weight, font style, bounded font size, display, whitespace and
underlining. It includes selector specificity and source order. Complex
selectors, box layout, external style sheets and CSS layout systems remain open.
The renderer uses a small bitmap font. Common Latin-1 letters currently use
their base glyphs and other unsupported characters use a question mark.

Documents are limited to 32 KiB, 1024 nodes, 64 style rules, 64 nesting levels
and 8192 rendered glyphs. A document exceeding a hard limit is rejected.
History retains 16 entries. The graphical window supports up to 480 by 300
client pixels. Fetching currently waits for a worker thread, so input is
processed again when the request finishes or times out.

The browser starts its network child while the local page renders, so router
discovery and address validation can finish before a remote request. It grants
the child the network right and read access to the single `ipv6-iid.key` file
needed for stable IPv6 address derivation. It does not grant general AFS access.

## Verification

`make html-test` checks parsing, entities, styling, layout, links, limits and
URL resolution, including radio grouping, required validation, single/multiple
select keyboard navigation, multiline textarea editing, CRLF GET encoding and
control hit testing.
`make browser-qemu-test` builds a desktop volume with test
documents, boots OVMF/QEMU, opens the browser from the shell, follows a local
link and navigates history. It resolves a hostname using an independent IPv6
DNS peer, submits a GET form to an independent HTTP peer and verifies the
request query including the selected radio and both values from the multiple
list as repeated ordered parameters, types and submits a multiline textarea,
checks framebuffer colors, resizes the window and closes the browser. Physical
AMD hardware remains unverified.

`make https-browser-qemu-test` repeats the graphical flow with a live TLS
peer and a temporary, explicitly provisioned test CA. It also verifies the
repeated multiple-list parameters in the encrypted request. Both QEMU browser tests
default to `EPYC-v4` so the guest exposes RDRAND for system-generated DNS IDs,
ports and TLS nonces. Set `AETHER_QEMU_CPU` to override the model; a model with
no random instruction makes DNS and HTTPS fail with a visible entropy error.

Form submission follows the supported subset of the
[HTML form control infrastructure](https://html.spec.whatwg.org/multipage/form-control-infrastructure.html).

The HTML processing model and default element presentation were informed by
the [HTML parsing standard](https://html.spec.whatwg.org/multipage/parsing.html)
and [rendering guidance](https://html.spec.whatwg.org/multipage/rendering.html).
The implementation covers the subset described above and does not claim full
HTML or CSS conformance.
