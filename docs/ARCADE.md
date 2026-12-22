# AETHER Arcade

AETHER Arcade is a native graphical AEX application containing three
small games. Open Games from the desktop or launcher, or press F6.

![AETHER Arcade running in QEMU](assets/aether-arcade-qemu.png)

## Games

| Game | Controls |
| --- | --- |
| Vector Drive | Left and right arrows or A/D change lanes. Click either side of the play area to change lanes. Avoid the other cars. |
| Sky Runner | Space or click to jump over obstacles. |
| Pulse Grid | Up and down arrows or W/S aim. Space sends a pulse. Click a position to aim and send a pulse. |

Select a game with 1, 2 or 3, or click its card. During a game, P pauses or
resumes, R restarts and Esc returns to the collection. Q closes the
collection. Losing window focus pauses the game until it is resumed.

## Implementation

The game rules live in `userspace/arcade_core.c`. A fixed simulation
step updates positions, collisions and scores. The window client in
`userspace/arcade.c` draws through the compositor and handles keyboard,
pointer, focus and resize events. The desktop icon is defined in
`assets/desktop/games.txt`.

Run `make arcade-test` for the host-side simulation tests. The QEMU
desktop test exercises the F6 shortcut, game selection, pause, resume,
return to the menu and launcher entry. Physical hardware remains untested.
