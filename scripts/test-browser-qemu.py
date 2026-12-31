#!/usr/bin/env python3
"""Exercise the graphical browser and an independent IPv6 HTTP peer in OVMF."""
import importlib.util
import ipaddress
import json
import os
from pathlib import Path
import shutil
import socket
import ssl
import argparse
import struct
import subprocess
import sys
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
# Browser DNS/TLS use the kernel random syscall. The generic qemu64 model does
# not expose RDRAND; use the AMD model by default while retaining an override.
os.environ.setdefault("AETHER_QEMU_CPU", "EPYC-v4")
sys.path[:0]=[str(ROOT/"tools"),str(ROOT/"scripts")]
import afs

def module(name, path):
    spec=importlib.util.spec_from_file_location(name,path)
    result=importlib.util.module_from_spec(spec); spec.loader.exec_module(result); return result

net=module("net_test",ROOT/"scripts/test-virtio-net.py")
screen=module("screen_test",ROOT/"scripts/test-uefi-user-compositor.py")

def require(condition,message):
    if not condition: raise AssertionError(message)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--https",action="store_true",help="exercise authenticated TLS with a temporary CA")
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(dir=ROOT/"build",prefix="browser-") as tmp:
        work=Path(tmp)
        (work/"index.html").write_text(
            "<p><a href='about.html#section'>Open local</a></p>"
            "<form action='about.html' method='get'><input name='q' required>"
            "<textarea name='note' required></textarea>"
            "<input type='checkbox' name='all'>"
            "<select name='theme'><option value='plain'>Plain</option><option value='deep'>Deep</option></select>"
            "<select name='topic' multiple><option value='one'>One</option>"
            "<option value='two'>Two</option><option value='three'>Three</option></select>"
            "<input type='radio' name='mode' value='safe' checked>"
            "<input type='radio' name='mode' value='fast'><button>Search</button></form>")
        scheme="https" if args.https else "http"
        (work/"about.html").write_text(
            "<h1 id='section' style='color:#14a03c'>Local</h1>"
            f"<p><a href='{scheme}://example.test:8080/page'>Open remote</a></p>"
            f"<form action='{scheme}://example.test:8080/redirect' method='get'>"
            "<input name='q' required><textarea name='note' required></textarea>"
            "<input type='checkbox' name='all'>"
            "<select name='theme'><option value='plain'>Plain</option><option value='deep'>Deep</option></select>"
            "<select name='topic' multiple><option value='one'>One</option>"
            "<option value='two'>Two</option><option value='three'>Three</option></select>"
            "<input type='radio' name='mode' value='safe' checked>"
            "<input type='radio' name='mode' value='fast'>"
            "<button>Search</button></form>")
        iid_key=work/"test-iid.key"
        iid_key.write_bytes(net.IID_SECRET)
        subprocess.run([sys.executable,ROOT/"scripts/build-desktop-image.py",
                        "--output",work/"afs.raw","--web-root",work,
                        "--iid-key",iid_key],
                       check=True,stdout=subprocess.DEVNULL)
        if args.https:
            sys.path.insert(0,str(ROOT/"tests"))
            from tls_fixture import make_certificates
            from cryptography.hazmat.primitives import serialization
            ca,cert,key=make_certificates(work,"example.test")
            der=ca.public_bytes(serialization.Encoding.DER)
            bundle=work/"tls-roots.atb"
            bundle.write_bytes(b"ATB1\x00\x01\x00\x00"+len(der).to_bytes(3,"big")+der)
            afs.put_file(work/"afs.raw","tls-roots.atb",bundle)
        shutil.copyfile(screen.OVMF_VARS,work/"vars.fd")
        with socket.socket() as listener:
            listener.bind(("127.0.0.1",0)); listener.listen(1); listener.settimeout(15)
            serial_path,qmp_path=work/"s",work/"q"
            command=[screen.QEMU,"-machine","q35","-cpu",screen.QEMU_CPU,"-smp","2","-m","256M",
                "-drive",f"if=pflash,unit=0,format=raw,readonly=on,file={screen.OVMF_CODE}",
                "-drive",f"if=pflash,unit=1,format=raw,file={work/'vars.fd'}",
                "-drive",f"format=raw,snapshot=on,file={ROOT/'build/AETHER-UEFI.img'},if=ide",
                "-drive",f"if=none,id=afs0,format=raw,snapshot=on,file={work/'afs.raw'}",
                "-device","virtio-blk-pci,drive=afs0,disable-modern=on",
                "-netdev",f"socket,id=net0,connect=127.0.0.1:{listener.getsockname()[1]}",
                "-device",f"virtio-net-pci,netdev=net0,disable-modern=on,mac={net.MAC.hex(':')}",
                "-display","none","-chardev",f"socket,id=ser,path={serial_path},server=on,wait=off",
                "-serial","chardev:ser","-qmp",f"unix:{qmp_path},server=on,wait=off",
                "-monitor","none","-no-reboot","-no-shutdown"]
            with (work/"errors").open("wb") as errors:
                proc=subprocess.Popen(command,stdout=errors,stderr=errors)
                try:
                    connection,_=listener.accept()
                    with connection, socket.socket(socket.AF_UNIX) as serial, socket.socket(socket.AF_UNIX) as qmp:
                        deadline=time.monotonic()+15
                        while not serial_path.exists() or not qmp_path.exists():
                            if proc.poll() is not None or time.monotonic()>deadline:
                                raise RuntimeError((work/"errors").read_text())
                            time.sleep(.05)
                        serial.connect(str(serial_path)); serial.settimeout(.3)
                        qmp.connect(str(qmp_path)); qmp.settimeout(15)
                        with qmp.makefile("rwb",buffering=0) as stream:
                            def response():
                                while True:
                                    line=stream.readline()
                                    if not line: raise RuntimeError("QMP closed")
                                    msg=json.loads(line)
                                    if "event" not in msg: return msg
                            def action(op,args):
                                stream.write(json.dumps({"execute":op,"arguments":args}).encode()+b"\r\n")
                                reply=response()
                                if "return" not in reply: raise RuntimeError(reply)
                            require("QMP" in response(),"QMP greeting missing")
                            action("qmp_capabilities",{})
                            output=bytearray()
                            def wait(marker,seconds=30):
                                until=time.monotonic()+seconds
                                while marker not in output:
                                    if time.monotonic()>until or proc.poll() is not None:
                                        raise TimeoutError(f"{marker!r}: {output[-2500:]!r}")
                                    try: part=serial.recv(4096)
                                    except TimeoutError: continue
                                    if not part: raise RuntimeError("serial closed")
                                    output.extend(part)
                            def move(dx,dy):
                                action("input-send-event",{"events":[
                                    {"type":"rel","data":{"axis":"x","value":dx}},
                                    {"type":"rel","data":{"axis":"y","value":dy}}]})
                                time.sleep(.15)
                            def click():
                                for down in (True,False):
                                    action("input-send-event",{"events":[{"type":"btn",
                                        "data":{"button":"left","down":down}}]})
                                    time.sleep(.1)
                            def color_present(rgb):
                                shot=work/"screen.ppm"; shot.unlink(missing_ok=True)
                                action("human-monitor-command",{"command-line":f"screendump {shot}"})
                                data=shot.read_bytes(); header,offset=screen.ppm_header(data)
                                width,height=map(int,header[1:3])
                                for y in range(90,min(130,height)):
                                    for x in range(89,min(490,width)):
                                        if screen.pixel(data,offset,x,y,width,height)==rgb: return True
                                return False
                            def page_color_present(rgb):
                                shot=Path("build/browser-qemu.ppm")
                                action("human-monitor-command",{"command-line":f"screendump {shot}"})
                                data=shot.read_bytes(); header,offset=screen.ppm_header(data)
                                width,height=map(int,header[1:3])
                                for y in range(75,min(310,height)):
                                    for x in range(89,min(530,width)):
                                        if screen.pixel(data,offset,x,y,width,height)==rgb: return True
                                return False
                            def save_capture(name):
                                destination = os.environ.get("AETHER_BROWSER_CAPTURE")
                                if destination:
                                    from PIL import Image
                                    shot = work / "capture.ppm"
                                    action("human-monitor-command", {"command-line": f"screendump {shot}"})
                                    with Image.open(shot) as image:
                                        image.save(Path(destination) / (name + ".png"))
                            def pixels_at(points):
                                shot=work/"resize.ppm"; shot.unlink(missing_ok=True)
                                action("human-monitor-command",{"command-line":f"screendump {shot}"})
                                data=shot.read_bytes(); header,offset=screen.ppm_header(data)
                                width,height=map(int,header[1:3])
                                return [screen.pixel(data,offset,x,y,width,height) for x,y in points]
                            wait(b"AETHER USER COMPOSITOR SERVICE READY")
                            serial.sendall(b"browse\n"); wait(b"AETHER BROWSER READY",45)
                            require(color_present((24,89,169)),"local link was not rendered")
                            save_capture("aether-browser-form")
                            def send_key(name):
                                action("send-key",{"keys":[{"type":"qcode","data":name}],"hold-time":80})
                                time.sleep(.3)
                            # Edit text, toggle checkbox and multiple options, then submit GET.
                            for name in ("tab","a","spc","b","tab","x","ret","y",
                                         "tab","spc","tab","right",
                                         "tab","right","spc","right","spc","tab","right","tab","ret"):
                                send_key(name)
                            deadline=time.monotonic()+20
                            while not color_present((20,160,60)):
                                if time.monotonic()>deadline: raise AssertionError("form submission failed")
                                time.sleep(.1)
                            save_capture("aether-browser-submitted")
                            send_key("b")
                            deadline=time.monotonic()+20
                            while not color_present((24,89,169)):
                                if time.monotonic()>deadline: raise AssertionError("form history failed")
                                time.sleep(.1)
                            for dx,dy in ((-100,-70),(-100,-36),(-20,0)): move(dx,dy)
                            click()
                            deadline=time.monotonic()+20
                            while not color_present((20,160,60)):
                                if time.monotonic()>deadline: raise AssertionError("local navigation failed")
                                time.sleep(.1)
                            action("send-key",{"keys":[{"type":"qcode","data":"b"}],"hold-time":80})
                            deadline=time.monotonic()+20
                            while not color_present((24,89,169)):
                                if time.monotonic()>deadline: raise AssertionError("back navigation failed")
                                time.sleep(.1)
                            action("send-key",{"keys":[{"type":"qcode","data":"f"}],"hold-time":80})
                            deadline=time.monotonic()+20
                            while not color_present((20,160,60)):
                                if time.monotonic()>deadline: raise AssertionError("forward navigation failed")
                                time.sleep(.1)
                            net.check_dad_probe(connection)
                            wait(b"AETHER IPV6 CONTROL READY",20)
                            net.test_router_discovery(connection,global_echo=False,dns=True)
                            time.sleep(1.2)  # Complete DAD before the browser starts its DNS lookup.
                            move(0,18)
                            for name in ("tab","a","spc","b","tab","x","ret","y",
                                         "tab","spc","tab","right",
                                         "tab","right","spc","right","spc","tab","right","tab","ret"):
                                send_key(name)
                            try:
                                serve_dns(connection)
                            except TimeoutError:
                                while True:
                                    try: output.extend(serial.recv(4096))
                                    except TimeoutError: break
                                print("Browser serial:",repr(output[-5000:]),flush=True)
                                raise
                            try:
                                if args.https: serve_https(connection,cert,key)
                                else: serve_http(connection)
                            except Exception:
                                while True:
                                    try: output.extend(serial.recv(4096))
                                    except TimeoutError: break
                                print("Browser serial:",repr(output[-5000:]),flush=True)
                                raise
                            deadline=time.monotonic()+30
                            while not color_present((192,32,48)):
                                if time.monotonic()>deadline:
                                    raise AssertionError(f"remote document not rendered: {output[-2000:]!r}")
                                time.sleep(.15)
                            scroll_marker=(1,166,84)
                            require(not page_color_present(scroll_marker),
                                    "bottom scroll marker appeared before wheel input")
                            # Move into the document viewport (not the window title bar).
                            move(230,250)
                            move(-200,-280)
                            move(20,70)
                            for _ in range(4):
                                action("input-send-event",{"events":[{"type":"btn",
                                    "data":{"button":"wheel-down","down":True}}]})
                                time.sleep(.12)
                            deadline=time.monotonic()+8
                            while not page_color_present(scroll_marker):
                                if time.monotonic()>deadline:
                                    raise AssertionError("wheel-down did not reveal the lower document")
                                time.sleep(.1)
                            for _ in range(4):
                                action("input-send-event",{"events":[{"type":"btn",
                                    "data":{"button":"wheel-up","down":True}}]})
                                time.sleep(.12)
                            deadline=time.monotonic()+8
                            while page_color_present(scroll_marker):
                                if time.monotonic()>deadline:
                                    raise AssertionError("wheel-up did not return to the document start")
                                time.sleep(.1)
                            require(color_present((192,32,48)),
                                    "document start was not visible after wheel-up")
                            # Restore the pre-scroll pointer position for the legacy resize checks.
                            move(-50,-40)
                            # Shrink the browser using the compositor's resize grip.
                            for dx,dy in ((100,70),(100,70),(100,64),(100,0),(20,0)):
                                move(dx,dy)
                            before=pixels_at([(515,310),(480,290)])
                            action("input-send-event",{"events":[{"type":"btn",
                                "data":{"button":"left","down":True}}]})
                            time.sleep(.15)
                            move(-20,-20)
                            action("input-send-event",{"events":[{"type":"btn",
                                "data":{"button":"left","down":False}}]})
                            deadline=time.monotonic()+20
                            while True:
                                after=pixels_at([(515,310),(480,290)])
                                if after[0]!=before[0] and after[1]==(32,52,77): break
                                if time.monotonic()>deadline: raise AssertionError("browser resize failed")
                                time.sleep(.15)
                            require(color_present((192,32,48)),"document lost after resize")
                            # Maximize and restore the live document after resizing.
                            for dx,dy in ((-38,-70),(0,-70),(0,-70),(0,-36)): move(dx,dy)
                            click()
                            deadline=time.monotonic()+45
                            while pixels_at([(500,360)])[0]!=(32,52,77):
                                if time.monotonic()>deadline:
                                    raise AssertionError("browser maximize failed")
                                time.sleep(.2)
                            for dx,dy in ((100,-40),(36,0)): move(dx,dy)
                            click()
                            deadline=time.monotonic()+30
                            while pixels_at([(85,42)])[0]!=(40,90,156):
                                if time.monotonic()>deadline:
                                    raise AssertionError("browser restore failed")
                                time.sleep(.2)
                            require(color_present((192,32,48)),"document lost after restore")
                            action("send-key",{"keys":[{"type":"qcode","data":"q"}],"hold-time":80})
                            wait(b"AETHER BROWSER CLOSED")
                            protocol="HTTPS" if args.https else "HTTP"
                            redirect=" and 302 relative redirect" if not args.https else " and 302 relative HTTPS redirect"
                            print(f"UEFI: browser links, history, GET forms, IPv6 DNS/{protocol}{redirect}, rendering, resize, maximize, restore and shutdown verified")
                finally:
                    proc.terminate()
                    try: proc.wait(timeout=3)
                    except subprocess.TimeoutExpired: proc.kill(); proc.wait()

def serve_dns(connection):
    local=net.stable_address("2001:db8:1::")
    server=ipaddress.IPv6Address("2001:db8:1::2").packed
    answer=ipaddress.IPv6Address("2001:db8:1::1").packed
    link=net.stable_address("fe80::")
    mac=bytes.fromhex("020000000001")
    while True:
        f=net.frame_read(connection,10)
        if len(f)>=86 and f[20]==58 and f[54]==135 and f[62:78]==server: break
    advertisement=bytes((136,0,0,0,0x60,0,0,0))+server+bytes((2,1))+mac
    net.frame_write(connection,net.icmpv6_frame(server,link,mac,net.MAC,advertisement,255))
    while True:
        f=net.frame_read(connection,10)
        if len(f)>=62 and f[20]==17 and f[38:54]==server: break
    answer_dns_frame(connection,f)

def answer_dns_frame(connection,f):
    local=net.stable_address("2001:db8:1::")
    server=ipaddress.IPv6Address("2001:db8:1::2").packed
    answer=ipaddress.IPv6Address("2001:db8:1::1").packed
    mac=bytes.fromhex("020000000001")
    port,dst,size=struct.unpack_from("!HHH",f,54)
    require(dst==53 and f[22:38]==local and size==len(f)-54 and
            not net.checksum(local+server+struct.pack("!I3xB",size,17)+f[54:]),"DNS datagram")
    query=f[62:]
    question=b"\x07example\x04test\x00"+struct.pack("!HH",28,1)
    require(len(query)>=12+len(question) and query[4:6]==b"\x00\x01" and
            query[6:12]==b"\x00\x00\x00\x00\x00\x01" and
            query[12:12+len(question)]==question,
            f"DNS AAAA question: {query!r}")
    # The browser advertises a 1232-byte UDP payload using a root-name OPT RR.
    require(query[12+len(question):]==b"\x00\x00\x29\x04\xd0\x00\x00\x00\x00\x00\x00",
            f"DNS EDNS OPT: {query!r}")
    # A server may answer an EDNS query without echoing an OPT record.
    response=bytearray(query[:-11])
    struct.pack_into("!H",response,2,0x8180)
    struct.pack_into("!H",response,6,1); struct.pack_into("!H",response,10,0)
    response+=struct.pack("!HHHIH",0xc00c,28,1,60,16)+answer
    udp=bytearray(struct.pack("!HHHH",53,port,8+len(response),0)+response)
    struct.pack_into("!H",udp,6,net.checksum(server+local+struct.pack("!I3xB",len(udp),17)+udp) or 0xffff)
    header=bytearray(40); header[0],header[6],header[7]=0x60,17,64
    struct.pack_into("!H",header,4,len(udp)); header[8:24],header[24:40]=server,local
    net.frame_write(connection,net.MAC+mac+b"\x86\xdd"+header+udp)

def tcp_peer(connection):
    local=net.stable_address("2001:db8:1::")
    peer=ipaddress.IPv6Address("2001:db8:1::1").packed
    mac=bytes.fromhex("020000000001")
    syn=None
    for _ in range(64):
        frame=net.frame_read(connection,10)
        if len(frame)>=86 and frame[20]==58 and frame[54]==135 and frame[62:78]==peer:
            advertisement=bytes((136,0,0,0,0x60,0,0,0))+peer+bytes((2,1))+mac
            link=net.stable_address("fe80::")
            net.frame_write(connection,net.icmpv6_frame(peer,link,mac,net.MAC,advertisement,255))
        if len(frame)>=74 and frame[20]==6 and frame[22:38]==local and frame[38:54]==peer:
            tcp=frame[54:]
            size=(tcp[12]>>4)*4
            if len(tcp)>=20 and size>=20 and tcp[13]&2:
                syn=(struct.unpack_from("!H",tcp)[0],struct.unpack_from("!I",tcp,4)[0])
                break
        if len(frame)>=62 and frame[20]==17 and frame[38:54]==ipaddress.IPv6Address("2001:db8:1::2").packed:
            answer_dns_frame(connection,frame)
    if syn is None: raise AssertionError("missing TCP SYN after neighbor discovery")
    def receive():
        while True:
            f=net.frame_read(connection,10)
            if len(f)<74 or f[20]!=6 or f[22:38]!=local or f[38:54]!=peer: continue
            tcp=f[54:]; size=(tcp[12]>>4)*4
            require(size>=20 and not net.checksum(local+peer+struct.pack("!I3xB",len(tcp),6)+tcp),"TCP checksum")
            port,dst,seq=struct.unpack_from("!HHI",tcp)
            receive.last_ack=struct.unpack_from("!I",tcp,8)[0]
            require(dst==8080,"TCP destination")
            return port,seq,tcp[13],tcp[size:]
    def send(port,seq,ack,flags,data=b""):
        tcp=bytearray(struct.pack("!HHIIHHHH",8080,port,seq&0xffffffff,ack&0xffffffff,
                                  0x5000|flags,4096,0,0)+data)
        struct.pack_into("!H",tcp,16,net.checksum(peer+local+struct.pack("!I3xB",len(tcp),6)+tcp))
        header=bytearray(40); header[0],header[6],header[7]=0x60,6,64
        struct.pack_into("!H",header,4,len(tcp)); header[8:24],header[24:40]=peer,local
        net.frame_write(connection,net.MAC+mac+b"\x86\xdd"+header+tcp)
    port,seq=syn
    client=(seq+1)&0xffffffff; remote=90000
    send(port,remote,client,0x12)
    return receive,send,port,client,remote

def serve_http(connection):
    receive,send,port,client,remote=tcp_peer(connection)
    request=bytearray()
    while not request.endswith(b"\r\n\r\n"):
        p,seq,flags,data=receive()
        if p!=port or not data: continue
        offset=(seq-client)&0xffffffff
        require(offset<=len(request),"out of order request")
        request.extend(data[min(len(data),len(request)-offset):])
        send(port,remote+1,client+len(request),0x10)
    require(request.startswith(b"GET /redirect?q=a+b&note=x%0D%0Ay&all=on&theme=deep&topic=two&topic=three&mode=fast HTTP/1.1\r\nHost: example.test:8080\r\n"),"HTTP redirect request")
    response=b"HTTP/1.1 302 Found\r\nLocation: /page\r\nContent-Length: 0\r\n\r\n"
    send(port,remote+1,client+len(request),0x18,response)
    while True:
        p,seq,flags,data=receive()
        if p==port and flags&1:
            send(port,remote+1+len(response),seq+1,0x11); break

    receive,send,port,client,remote=tcp_peer(connection)
    request=bytearray()
    while not request.endswith(b"\r\n\r\n"):
        p,seq,flags,data=receive()
        if p!=port or not data: continue
        offset=(seq-client)&0xffffffff
        require(offset<=len(request),"out of order final request")
        request.extend(data[min(len(data),len(request)-offset):])
        send(port,remote+1,client+len(request),0x10)
    require(request.startswith(b"GET /page HTTP/1.1\r\nHost: example.test:8080\r\n"),
            f"HTTP final request after redirect: {request!r}")
    rows="".join(f"<p>Scroll test row {index:02d} with enough text</p>"
                  for index in range(24))
    body=("<p style='color:#c02030'>Remote document start</p>"+rows+
          "<p style='color:#01a654'>BOTTOM SCROLL MARKER</p>").encode()
    response=b"HTTP/1.1 200 OK\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body
    send(port,remote+1,client+len(request),0x18,response)
    while True:
        p,seq,flags,data=receive()
        if p==port and flags&1:
            send(port,remote+1+len(response),seq+1,0x11); break

def serve_https(connection,cert,key,redirected=False):
    """OpenSSL MemoryBIO peer over the same isolated Ethernet fixture."""
    receive,send,port,client,remote=tcp_peer(connection)
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version=context.maximum_version=ssl.TLSVersion.TLSv1_3
    context.load_cert_chain(cert,key)
    incoming,outgoing=ssl.MemoryBIO(),ssl.MemoryBIO()
    tls=context.wrap_bio(incoming,outgoing,server_side=True)
    received=bytearray()
    request=bytearray()
    queued=bytearray()
    sent=acked=remote+1
    handshake=False
    responded=False
    while True:
        p,seq,flags,data=receive()
        if p!=port: continue
        if flags&4: raise AssertionError("TCP reset during TLS")
        if flags&1:
            send(port,sent,client+len(received)+1,0x11)
            require(responded,"TLS connection closed before response")
            if not redirected: return serve_https(connection,cert,key,True)
            return
        if data:
            offset=(seq-client)&0xffffffff
            require(offset<=len(received),"out of order TLS data")
            fresh=data[min(len(data),len(received)-offset):]
            received.extend(fresh)
            if fresh:
                incoming.write(fresh)
                try:
                    if not handshake:
                        tls.do_handshake()
                        handshake=True
                    if handshake and not responded:
                        while True:
                            part=tls.read(4096)
                            if not part: break
                            request.extend(part)
                            if b"\r\n\r\n" in request:
                                if redirected:
                                    require(request.startswith(b"GET /page HTTP/1.1\r\nHost: example.test:8080\r\n"),
                                            f"HTTPS final request after redirect: {request!r}")
                                    rows="".join(f"<p>Scroll test row {index:02d} with enough text</p>"
                                                  for index in range(24))
                                    body=("<p style='color:#c02030'>Remote document start</p>"+rows+
                                          "<p style='color:#01a654'>BOTTOM SCROLL MARKER</p>").encode()
                                    response=b"HTTP/1.1 200 OK\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body
                                else:
                                    require(request.startswith(b"GET /redirect?q=a+b&note=x%0D%0Ay&all=on&theme=deep&topic=two&topic=three&mode=fast HTTP/1.1\r\nHost: example.test:8080\r\n"),
                                            "HTTPS redirect request")
                                    response=b"HTTP/1.1 302 Found\r\nLocation: /page\r\nContent-Length: 0\r\n\r\n"
                                tls.write(response)
                                responded=True
                                break
                except ssl.SSLWantReadError: pass
                if outgoing.pending: queued.extend(outgoing.read())
        # The guest advertises a bounded receive window. Send one segment at a time.
        if data:
            send(port,sent,client+len(received),0x10)
        if sent==acked and queued:
            part=bytes(queued[:1000]); del queued[:len(part)]
            send(port,sent,client+len(received),0x18,part)
            sent+=len(part)
        # ACKs are exposed by tcp_peer for flow control.
        ack=receive.last_ack
        if ack is not None and ack>acked and ack<=sent:
            acked=ack
            if sent==acked and queued:
                part=bytes(queued[:1000]); del queued[:len(part)]
                send(port,sent,client+len(received),0x18,part)
                sent+=len(part)

if __name__=="__main__":
    main()
