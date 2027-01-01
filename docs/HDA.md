# High Definition Audio

## Current scope

AETHER's first HD Audio milestone discovers an HDA controller through PCI,
maps its memory BAR, enables PCI memory and bus-master access, resets the codec
link, starts 256-entry CORB/RIRB DMA rings and reads the codec vendor/device ID
with the standard `Get Parameter` verb. It then walks the codec's bounded
function-group and widget node ranges, recording audio function groups, total
widgets, output converters and pin-complex widgets. A software RIRB read cursor
distinguishes each command's response, and polling acknowledges each RIRB
interrupt status so the controller accepts the next command at its response
threshold. It parses short and long connection-list entries, expands bounded
NID ranges, checks output pin capabilities and finds a bounded upstream path
from a pin to an output converter. The driver currently keeps one controller
and one codec selected. After finding a route, it saves the selected input
index for each widget in the path, programs connection selectors on widgets
with multiple inputs, and reads each selector back. It then reads the pin
widget control, sets the output-enable bit while preserving other controls,
and verifies the bit by reading back. It queries the output converter's PCM
capabilities, programs 48 kHz/16-bit/stereo PCM, and reads the format back. A
test-only path resets one output stream descriptor, sets the converter's
stream tag, fills a 32 KiB stereo PCM buffer, installs a two-entry BDL with an
interrupt-on-completion flag on each entry, and starts the stream. It requires
`LPIB` to advance through at least half the buffer and wrap into the next
cycle before stopping it. The test also checks that QEMU captured nonzero
stereo PCM in a WAV file. This remains test-only: normal boot does not start
audio, and there is no audio syscall or service.

On 2027-01-01, `make hda-qemu-test` passed with QEMU 11.1.4, `intel-hda` and
`hda-output` under SeaBIOS and OVMF. Both paths discovered codec address 0,
ID `1af4:0012`, with one audio function group, two widgets, one output
converter and one pin-complex widget. The test finds the path from DAC node 2
to pin node 3, reads back format `0x0011`, then verifies `LPIB` passes the
second BDL half and wraps into the next cycle. Both tests captured thousands of
stereo PCM frames with positive and negative samples in each channel. The guest
descriptor is configured and read back as
48 kHz, 16-bit stereo; QEMU's WAV backend resampled its captured output to
44.1 kHz. The backend leaves RIFF length fields unset, so the test harness
validates the PCM layout and fills those two length fields after QMP shutdown
before parsing samples. This verifies sample delivery to QEMU's emulated
backend, not audible playback on a speaker. QEMU's tested route has one
connection per route widget, so multi-input selector writes are implemented
but not exercised. HDA interrupt delivery remains open. QEMU's emulated codec
is not the AMD HD Audio hardware inventoried on the development machine.

## Test

With the local QEMU and OVMF bundle selected through the standard environment
variables, run:

```sh
make hda-qemu-test
```

The test builds dedicated BIOS and UEFI images that fail boot if codec
discovery, output configuration or test-only DMA progress fails. QEMU's WAV
backend captures the test stream; the harness requires nonzero stereo samples
and closes QEMU through QMP before reading the capture. Normal builds probe an
available HDA controller and continue boot if no supported controller is
present.

## Next work

The next driver stages are HDA interrupt handling, a ring-3 audio API and a
desktop sound service. Hotplug, capture, multiple codecs/controllers and
physical AMD compatibility remain unverified or
unimplemented.

Register layout and command-ring behavior follow the
[Intel High Definition Audio Specification](https://www.intel.la/content/dam/www/public/us/en/documents/product-specifications/high-definition-audio-specification.pdf).
