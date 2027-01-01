#!/usr/bin/env python3
"""Discover an HDA codec through the guest PCI controller under BIOS and UEFI."""
from __future__ import annotations

import os
from pathlib import Path
import re
import selectors
import shutil
import socket
import struct
import subprocess
import time
import tempfile
import wave

ROOT=Path(__file__).resolve().parents[1]
MATCH=re.compile(rb"AETHER HDA codec address=(\d+) id=([0-9a-fA-F]{4}:[0-9a-fA-F]{4}) discovery=PASS groups=(\d+) widgets=(\d+) outputs=(\d+) pins=(\d+) path=PASS dac=(\d+) pin=(\d+) length=(\d+) route=PASS format=PASS fmt=0011 pin_enable=PASS")
DMA_MARKER=b"AETHER HDA DMA cyclic=PASS"

def run(firmware: str, work: Path) -> None:
    qemu=os.environ.get("AETHER_QEMU","qemu-system-x86_64")
    cpu=os.environ.get("AETHER_QEMU_CPU","EPYC-v4")
    wav_path=work/f"{firmware.lower()}-hda.wav"
    qmp_path=work/f"{firmware.lower()}-qmp.sock"
    command=[qemu,"-machine","pc" if firmware=="BIOS" else "q35","-cpu",cpu,
             "-smp","2","-m","256M","-display","none","-serial","stdio",
             "-monitor","none","-qmp",f"unix:{qmp_path},server=on,wait=off",
             "-no-reboot","-no-shutdown",
             "-audiodev",f"wav,id=hdaout,path={wav_path}","-device","intel-hda",
             "-device","hda-output,audiodev=hdaout"]
    if firmware=="UEFI":
        code=Path(os.environ.get("AETHER_OVMF_CODE","/usr/share/edk2/ovmf/OVMF_CODE.fd"))
        variables=Path(os.environ.get("AETHER_OVMF_VARS","/usr/share/edk2/ovmf/OVMF_VARS.fd"))
        copy=work/"OVMF_VARS.fd"
        shutil.copyfile(variables,copy)
        command += ["-drive",f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive",f"if=pflash,unit=1,format=raw,file={copy}"]
    image=ROOT/"build"/("AETHER.img" if firmware=="BIOS" else "AETHER-UEFI.img")
    command += ["-drive",f"format=raw,snapshot=on,file={image},if=ide"]
    proc=subprocess.Popen(command,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT)
    output=bytearray()
    matched=False
    try:
        assert proc.stdout is not None
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout,selectors.EVENT_READ)
            deadline=time.monotonic()+45
            while time.monotonic()<deadline and proc.poll() is None:
                if not selector.select(.25): continue
                chunk=os.read(proc.stdout.fileno(),4096)
                if not chunk: break
                output.extend(chunk)
                match=MATCH.search(output)
                if match:
                    if DMA_MARKER not in output:
                        continue
                    address=int(match.group(1)); codec=match.group(2).decode()
                    groups,widgets,outputs,pins,dac,pin,length=map(int,match.groups()[2:])
                    if (address>15 or codec=="0000:0000" or not groups or not widgets or
                        not outputs or not pins or not dac or not pin or length<2):
                        raise AssertionError(f"invalid HDA codec record: {match.group()!r}")
                    matched=True
                    print(f"{firmware}: HDA codec address={address} id={codec}; groups={groups} widgets={widgets} output_converters={outputs} pin_complexes={pins}; route DAC={dac} to pin={pin}; PCM format readback and cyclic BDL DMA passed")
                    break
                markers=(b"AETHER HDA discovery failed:",b"AETHER HDA DMA playback failed:")
                if any((at:=output.find(marker))>=0 and b"\n" in output[at:]
                       for marker in markers): break
        if not matched:
            raise AssertionError(f"{firmware} HDA playback failed: {output[-4000:]!r}")
    finally:
        if proc.poll() is None:
            deadline=time.monotonic()+3
            while time.monotonic()<deadline and proc.poll() is None:
                try:
                    with socket.socket(socket.AF_UNIX,socket.SOCK_STREAM) as qmp:
                        qmp.settimeout(.25)
                        qmp.connect(str(qmp_path))
                        qmp.recv(4096)
                        qmp.sendall(b'{"execute":"qmp_capabilities"}\r\n')
                        qmp.recv(4096)
                        qmp.sendall(b'{"execute":"quit"}\r\n')
                        break
                except (OSError,socket.timeout):
                    time.sleep(.05)
            try: proc.wait(timeout=3)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if proc.stdout is not None: proc.stdout.close()
    try:
        # QEMU's WAV backend leaves streaming RIFF length fields zero. Once
        # QMP has closed the device, recover those fields from the file size.
        raw=wav_path.read_bytes()
        if (len(raw)>=44 and raw[:4]==b"RIFF" and raw[8:16]==b"WAVEfmt " and
                raw[36:40]==b"data" and raw[4:8]==b"\0\0\0\0" and
                raw[40:44]==b"\0\0\0\0"):
            data_bytes=len(raw)-44
            if data_bytes%4:
                raise AssertionError(f"{firmware} HDA WAV has a partial stereo frame: {data_bytes} bytes")
            fixed=bytearray(raw)
            struct.pack_into("<I",fixed,4,len(fixed)-8)
            struct.pack_into("<I",fixed,40,data_bytes)
            wav_path.write_bytes(fixed)
        with wave.open(str(wav_path),"rb") as capture:
            channels=capture.getnchannels(); width=capture.getsampwidth()
            rate=capture.getframerate(); frames=capture.getnframes()
            samples=capture.readframes(min(frames,8192))
        stereo=list(struct.iter_unpack("<hh",samples))
        left=[frame[0] for frame in stereo]; right=[frame[1] for frame in stereo]
        if channels!=2 or width!=2 or rate<=0 or frames<256 or not samples or \
                not left or min(left)>=0 or max(left)<=0 or min(right)>=0 or max(right)<=0:
            raise AssertionError(f"{firmware} HDA WAV has no bipolar stereo PCM signal: "
                                 f"channels={channels} width={width} rate={rate} frames={frames}")
        print(f"{firmware}: HDA WAV captured {frames} stereo PCM frames at {rate} Hz "
              f"(left {min(left)}..{max(left)}, right {min(right)}..{max(right)})")
    except (OSError,wave.Error) as failure:
        preview=wav_path.read_bytes()[:32] if wav_path.exists() else b""
        size=wav_path.stat().st_size if wav_path.exists() else 0
        raise AssertionError(f"{firmware} HDA WAV capture could not be validated: {failure}; "
                             f"size={size} header={preview!r}") from failure

if __name__=="__main__":
    with tempfile.TemporaryDirectory(dir=ROOT/"build",prefix="hda-") as temp:
        for mode in ("BIOS","UEFI"):
            run(mode,Path(temp))
