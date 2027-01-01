# AETHER Terminal

AETHER Terminal is a native AEX window client. Open it from the desktop icon,
the AETHER launcher, or F5. The serial shell also accepts `terminal` when the
compositor is running. The window supports the usual move, minimize, maximize
and close controls.

![AETHER Terminal running in QEMU](assets/aether-terminal-qemu.png)

## Using the shell

The prompt shows the current AFS directory. Commands operate on the mounted
volume. Relative paths are resolved from the prompt directory and absolute
paths begin with `/`.

| Command | Action |
| --- | --- |
| `help`, `version`, `pwd` | Show commands, the system name, or the current directory. |
| `df` | Show mounted AFS capacity, used blocks, and free blocks (4 KiB per block). |
| `free` | Show managed physical memory, allocated and free pages, and free memory above 1 GiB (in KiB). |
| `cd [PATH]`, `ls [PATH]` | Change directory or list entries. A trailing slash identifies a directory. |
| `cat PATH` | Display file contents as text. Nonprintable bytes appear as question marks. |
| `mkdir PATH`, `rm PATH`, `mv OLD NEW` | Create a directory, delete an entry, or rename or move an entry. |
| `echo [TEXT]`, `clear` | Print arguments or clear the scrollback. |
| `set NAME VALUE`, `unset NAME`, `env` | Set, remove, or list session-local variables. |
| `source PATH` | Run a bounded line-based AFS script in the current terminal session. |
| `run NAME [ARGS]` | Launch a root-level AEX and display its console output. |
| `reboot`, `poweroff` | Restart or power off AETHER through ACPI. These commands require the `SYSTEM_CONTROL` right. |
| `exit` | Close the terminal. |

Quotes group arguments and a backslash escapes the next character. Use the
arrow keys to edit the line and recall history. Home and End move to the
line boundaries. Page Up and Page Down scroll the output. Ctrl+A and Ctrl+E
also move to the boundaries, Ctrl+L clears the screen, and Ctrl+C cancels
the current line or requests termination of a running child. Ctrl+D closes
an empty prompt. The input caret blinks while the window is idle and becomes
visible again when a key arrives.

For example, `run hello "hello from AETHER"` runs the included example
program and displays its argument. `run readline` starts a program that
prompts for a line. Type and edit the line, then press Enter. Ctrl+D at an
empty line closes the child's input. Ctrl+C requests that the child stop.

![A child reading an edited line in QEMU](assets/aether-terminal-input-qemu.png)

Programs launched by the terminal receive no AFS or network rights. They can
still use their normal nonprivileged syscalls. The terminal itself receives
AFS rights to support the file commands.

## Pipes and redirection

Use `|` to connect a command to the next stage. A pipeline can contain up
to four stages, including an initial `echo` or `cat` source. Program stages
use `run NAME [ARGS]`. For example, the development image includes a byte
stream utility for exercising the interface.

```text
echo hello | run stream count
run stream generate 100000 | run stream copy | run stream check 100000
run stream generate 20000 > sample
run stream check 20000 < sample
echo another-line >> notes
```

The `<` operator supplies a file to the first program. The `>` and `>>`
operators write or append the final output. Quote or escape operators to
pass them as literal arguments. Output files are written after all program
stages exit successfully. Appending takes a snapshot of the existing file
when the command starts. Concurrent changes to that file are not merged.
AFS limits the resulting file to 64 KiB.

## Variables and scripts

Variable names start with a letter or underscore and contain letters, digits,
or underscores. Set a value with `set NAME VALUE`; remaining arguments are
joined with spaces. Use `$NAME` or `${NAME}` in command arguments. Undefined
variables expand to an empty string. Values are local to the terminal session,
with a 16-entry table and a 127-byte limit per value. Pipelines are parsed
before expansion; expanded values remain within their original argument or
redirection path, so `|`, `<`, and `>` inside a value do not add operators.

`source PATH` reads an AFS text file and runs one command per line. Empty lines
and lines whose first non-space character is `#` are ignored. Lines are limited
to 255 bytes and nested sources to four levels. Scripts can use the terminal's
AFS commands and variables, plus nested `if`, `else`, and `fi` blocks to depth
four. Conditions support `defined NAME`, `$VALUE == TEXT`, and
`$VALUE != TEXT`; inactive branches are skipped. Malformed blocks, duplicate
`else`, and a missing `fi` fail the script. A script cannot leave a child or
pipeline running; such a command is stopped and reported as an error. Loops,
positional parameters, and an independent exit status are not supported.

## Current limits

Interactive child input is line-oriented and echoed by the terminal. Password masking
and raw keyboard input are not supported. A plain `run` uses the older
capture interface, which reports truncation if its 4096-byte queue fills.
Pipeline stages use backpressure. Capture applies to the created task's console writes, and does not
automatically extend to its threads. The terminal keeps 128 logical output
lines and 32 history entries in memory for the current session.

## Implementation and checks

The client uses buffered compositor text and fill requests, then presents
the changed window content. Text requests are bounded and checked against
window ownership and dimensions. Syscalls 59 and 60 provide lossless output and raw byte input for pipeline
programs. Syscall 57 drains captured output and syscall 58 supplies input or
closes the stream. The older capture interface remains available through
syscall 56. See the [syscall ABI](SYSCALL_ABI.md).

`make terminal-test` checks path resolution and argument parsing.
`make terminal-env-test` checks variable validation, updates, removal, expansion,
table limits and malformed references.
`make terminal-pipeline-test` checks operator parsing and invalid syntax.
`make terminal-script-test` checks condition evaluation, nesting, skipped
branches and malformed block structure.
`make task-input-test` checks queue capacity, wraparound and EOF.
`make desktop-image-qemu-test` exercises the terminal shortcut, desktop icon,
launcher, directory creation, child execution, edited input, EOF, pipelines,
redirection and close controls in QEMU. It also checks session variable
expansion and an AFS script.
The same test verifies ACPI poweroff from the graphical terminal and checks
that an ordinary child cannot invoke either power-control syscall.
The input test compares rendered glyphs with the expected child output.
The desktop test also accepts `--system-disk` and `--bios` to exercise the
GPT image through UEFI and BIOS. Physical hardware remains untested.
