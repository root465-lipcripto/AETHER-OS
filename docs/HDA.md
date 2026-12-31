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
capabilities, programs 48 kHz/16-bit/stereo PCM, and reads the format back. It
does not configure a stream descriptor or PCM buffer, and it does not expose
an audio syscall or service.

On 2026-12-31, `make hda-qemu-test` passed with QEMU `intel-hda` and
`hda-duplex` under SeaBIOS and OVMF. Both paths discovered codec address 0,
ID `1af4:0022`, with one audio function group, four widgets, one output
converter and two pin-complex widgets discovered. The test finds the output
path from DAC node 2 to line-out pin node 3 through two widgets and verifies
pin output-enable readback under both firmware paths. This verifies controller
reset, repeated DMA-ring commands, RIRB acknowledgements, connection traversal,
selector/pin-control setup, and converter-format readback of `0x0011`. QEMU's
tested route has only one connection per route widget, so selector writes for
a multi-input widget are implemented
but not exercised by this fixture. Audible playback and capture are not
verified. The emulated codec is QEMU's device, not the AMD HD Audio hardware
inventoried on the development machine.

## Test

With the local QEMU and OVMF bundle selected through the standard environment
variables, run:

```sh
make hda-qemu-test
```

The test builds dedicated BIOS and UEFI images that fail boot if codec
discovery fails. Normal builds probe an available HDA controller and continue
boot if no supported controller is present.

## Next work

The next driver stages are bounded DMA playback and a ring-3 audio API. HDA interrupts,
hotplug, capture, multiple codecs/controllers, physical AMD compatibility and
a desktop sound service remain unverified or unimplemented.

Register layout and command-ring behavior follow the
[Intel High Definition Audio Specification](https://www.intel.la/content/dam/www/public/us/en/documents/product-specifications/high-definition-audio-specification.pdf).
