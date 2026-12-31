#!/usr/bin/env python3
"""Discover an HDA codec through the guest PCI controller under BIOS and UEFI."""
from __future__ import annotations

import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import time
import tempfile

ROOT=Path(__file__).resolve().parents[1]
MATCH=re.compile(rb"AETHER HDA codec address=(\d+) id=([0-9a-fA-F]{4}:[0-9a-fA-F]{4}) discovery=PASS groups=(\d+) widgets=(\d+) outputs=(\d+) pins=(\d+) path=PASS dac=(\d+) pin=(\d+) length=(\d+) route=PASS format=PASS fmt=0011 pin_enable=PASS")
DMA_MARKER=b"AETHER HDA DMA progress=PASS"

def run(firmware: str, work: Path) -> None:
    qemu=os.environ.get("AETHER_QEMU","qemu-system-x86_64")
    cpu=os.environ.get("AETHER_QEMU_CPU","EPYC-v4")
    command=[qemu,"-machine","pc" if firmware=="BIOS" else "q35","-cpu",cpu,
             "-smp","2","-m","256M","-display","none","-serial","stdio",
             "-monitor","none","-no-reboot","-no-shutdown",
             "-audiodev","none,id=hdaout","-device","intel-hda",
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
                    print(f"{firmware}: HDA codec address={address} id={codec}; groups={groups} widgets={widgets} output_converters={outputs} pin_complexes={pins}; route DAC={dac} to pin={pin}; PCM format readback and nonzero DMA progress passed")
                    break
                markers=(b"AETHER HDA discovery failed:",b"AETHER HDA DMA playback failed:")
                if any((at:=output.find(marker))>=0 and b"\n" in output[at:]
                       for marker in markers): break
        if not matched:
            raise AssertionError(f"{firmware} HDA playback failed: {output[-4000:]!r}")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try: proc.wait(timeout=3)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if proc.stdout is not None: proc.stdout.close()

if __name__=="__main__":
    with tempfile.TemporaryDirectory(dir=ROOT/"build",prefix="hda-") as temp:
        for mode in ("BIOS","UEFI"):
            run(mode,Path(temp))
