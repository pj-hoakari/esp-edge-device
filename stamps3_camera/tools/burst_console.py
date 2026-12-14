import argparse
import asyncio
import random
import statistics
import struct
import sys
import time
import urllib.request
from pathlib import Path

from aiortc import RTCPeerConnection, RTCSessionDescription

JPEG_CHUNK = 12000
JPEG_MAX_FRAME = 256 * 1024


def wrap_diff(a, b):
    return ((a - b + 2**31) % 2**32) - 2**31


class JpegAssembler:
    def __init__(self):
        self.frames = {}
        self.done = set()

    def push(self, buf):
        if len(buf) <= 20 or len(buf) > JPEG_CHUNK + 20:
            return None
        magic, fid, total, offset, ts = struct.unpack_from("<4sIIII", buf)
        length = len(buf) - 20
        if magic != b"JPG1" or total < 4 or total > JPEG_MAX_FRAME or offset >= total:
            return None
        if offset % JPEG_CHUNK or length != min(JPEG_CHUNK, total - offset):
            return None
        if fid in self.done:
            return None
        frame = self.frames.setdefault(fid, {"total": total, "parts": {}, "ts": ts})
        if frame["total"] != total:
            return None
        frame["parts"][offset] = bytes(buf[20:])
        if len(frame["parts"]) != -(-total // JPEG_CHUNK):
            return None
        del self.frames[fid]
        data = b"".join(frame["parts"][k] for k in sorted(frame["parts"]))
        if data[:2] != b"\xff\xd8" or data[-2:] != b"\xff\xd9":
            return None
        self.done.add(fid)
        return fid, ts, data


class Console:
    def __init__(self, device, save, ping_every, loss=0.0):
        self.device = device
        self.loss = loss
        self.dropped = 0
        self.ping_every = ping_every
        self.save = save
        self.pc = RTCPeerConnection()
        self.channel = None
        self.control = None
        self.opened = asyncio.Event()
        self.control_opened = asyncio.Event()
        self.closed = asyncio.Event()
        self.assembler = JpegAssembler()
        self.frames = []
        self.ends = {}
        self.end_at = {}
        self.end_event = asyncio.Event()
        self.pinging = True
        self.late_frames = 0

    async def connect(self):
        self.control = self.pc.createDataChannel("control")
        self.control.on("message", self.on_control)
        self.control.on("open", self.control_opened.set)

        @self.pc.on("datachannel")
        def on_datachannel(channel):
            if channel.label != "jpeg":
                return
            self.channel = channel
            self.opened.set()
            channel.on("message", self.on_message)
            channel.on("close", self.closed.set)

        @self.pc.on("connectionstatechange")
        def on_state():
            print(f"connection {self.pc.connectionState}")
            if self.pc.connectionState in ("failed", "closed"):
                self.closed.set()

        await self.pc.setLocalDescription(await self.pc.createOffer())
        request = urllib.request.Request(
            f"http://{self.device}/offer", data=self.pc.localDescription.sdp.encode(),
            headers={"Content-Type": "application/sdp"}, method="POST")
        answer = await asyncio.to_thread(lambda: urllib.request.urlopen(request, timeout=15).read().decode())
        await self.pc.setRemoteDescription(RTCSessionDescription(answer, "answer"))
        await asyncio.wait_for(asyncio.gather(self.opened.wait(), self.control_opened.wait()), 20)
        if self.loss:
            ice = self.pc.sctp.transport.transport
            recv = ice._recv

            async def lossy_recv():
                while True:
                    data = await recv()
                    if random.random() >= self.loss:
                        return data
                    self.dropped += 1

            ice._recv = lossy_recv
        asyncio.ensure_future(self.ping_loop())

    def on_control(self, message):
        if isinstance(message, str) and message.startswith("END:"):
            bid, sent, first, last = (int(v) for v in message.split(":")[1:])
            self.ends[bid] = (sent, first, last)
            self.end_at[int(bid)] = time.monotonic()
            self.end_event.set()

    def on_message(self, message):
        if isinstance(message, str):
            return
        frame = self.assembler.push(message)
        if not frame:
            return
        fid, ts, data = frame
        self.frames.append((time.monotonic(), fid, ts, len(data)))
        if self.channel.readyState == "open":
            self.channel.send(f"ACK:{fid}")
        if self.save:
            Path(self.save, f"{fid:06d}.jpg").write_bytes(data)

    def send(self, text):
        if self.control.readyState == "open":
            self.control.send(text)

    async def ping_loop(self):
        while not self.closed.is_set():
            if self.pinging:
                self.send("PING")
            await asyncio.sleep(self.ping_every)

    async def wait_end(self, bid, stall=30):
        seen, since = len(self.frames), time.monotonic()
        while bid not in self.ends:
            try:
                await asyncio.wait_for(self.end_event.wait(), 1)
                self.end_event.clear()
            except asyncio.TimeoutError:
                if len(self.frames) != seen:
                    seen, since = len(self.frames), time.monotonic()
                elif time.monotonic() - since > stall:
                    print(f"burst {bid}: no END and no frame for {stall} s")
                    return

    async def burst(self, bid, count, interval_ms):
        start = len(self.frames)
        self.ends.pop(bid, None)
        self.end_event.clear()
        requested = time.monotonic()
        self.send(f"BURST:{bid}:{count}:{interval_ms}")
        await self.wait_end(bid)
        await asyncio.sleep(1.5)
        frames = sorted(self.frames[start:], key=lambda f: f[1])
        if bid in self.end_at:
            lag = self.end_at[bid] - requested - (count - 1) * interval_ms / 1000
            print(f"burst {bid}: END {lag * 1000:.0f} ms after the last capture slot")
            late = sum(1 for f in frames if f[0] > self.end_at[bid])
            print(f"burst {bid}: {late} frame(s) arrived after END")
            self.late_frames += late
        return self.ends.get(bid), frames


failures = []
totals = {"requested": 0, "sent": 0, "received": 0}


def check(ok, label):
    print(("PASS " if ok else "FAIL ") + label)
    if not ok:
        failures.append(label)


def report_burst(bid, count, interval_ms, end, frames):
    sent, first, last = end or (None, None, None)
    totals["requested"] += count
    totals["sent"] += sent or 0
    totals["received"] += len(frames)
    spacing = [b[2] - a[2] for a, b in zip(frames, frames[1:])]
    arrival = [round((b[0] - a[0]) * 1000) for a, b in zip(frames, frames[1:])]
    sizes = [f[3] for f in frames]
    print(f"burst {bid}: END sent={sent} ids={first}..{last}, received={len(frames)}, device timestamp spacing ms={spacing}, "
          f"arrival spacing ms={arrival}, sizes={sizes}")
    check(sent == count, f"burst {bid}: device reports {count} frames sent")
    check(len(frames) == count, f"burst {bid}: {count} frames assembled")
    if sent:
        inside = all(wrap_diff(f[1], first) >= 0 and wrap_diff(last, f[1]) >= 0 for f in frames)
        check(inside, f"burst {bid}: received frame ids within the END range")
    if spacing:
        dev = sorted(abs(d - interval_ms) for d in spacing)
        print(f"burst {bid}: spacing deviation ms p90={dev[int(len(dev) * 0.9)]} max={dev[-1]}")
        median = statistics.median(spacing)
        check(abs(median - interval_ms) <= 50, f"burst {bid}: median spacing {median} ms near {interval_ms} ms")


async def frames_during(console, seconds):
    before = len(console.frames)
    await asyncio.sleep(seconds)
    return len(console.frames) - before


async def run(args):
    if args.save:
        Path(args.save).mkdir(parents=True, exist_ok=True)
    console = Console(args.device, args.save, args.ping_every, args.loss)
    await console.connect()
    print("jpeg channel open")
    check(await frames_during(console, 3) == 0, "no frames before the first request")
    for i in range(args.bursts):
        bid = 1000 + i
        end, frames = await console.burst(bid, args.count, args.interval)
        report_burst(bid, args.count, args.interval, end, frames)
        if i + 1 < args.bursts:
            idle = await frames_during(console, args.idle)
            check(idle == 0, f"no frames during {args.idle} s idle")
    console.send(f"BURST:1:{args.count}:{args.interval}")
    console.send(f"BURST:2:{args.count}:{args.interval}")
    await console.wait_end(1)
    await asyncio.sleep(1.5)
    check(1 in console.ends and 2 not in console.ends, "a request during a burst is ignored")

    if args.silence:
        console.pinging = False
        await asyncio.sleep(args.silence_wait)
        console.pinging = True
        end, frames = await console.burst(99, args.count, args.interval)
        check(end is None and not frames, f"device closed the peer after {args.silence_wait} s without a message")
        await console.pc.close()
        again = Console(args.device, args.save, args.ping_every, args.loss)
        await again.connect()
        end, frames = await again.burst(1, args.count, args.interval)
        report_burst(1, args.count, args.interval, end, frames)
        await again.pc.close()
    else:
        await console.pc.close()
    print(f"frames after END in total: {console.late_frames}")
    print(f"frames requested {totals['requested']}, sent {totals['sent']}, received {totals['received']}, "
          f"datagrams dropped {console.dropped}")
    print("OK" if not failures else f"{len(failures)} check(s) failed")
    return 0 if not failures else 1


def main():
    parser = argparse.ArgumentParser(description="Act as the observation page for a StampS3 burst camera")
    parser.add_argument("device", help="device IPv4 address")
    parser.add_argument("--bursts", type=int, default=3)
    parser.add_argument("--count", type=int, default=5)
    parser.add_argument("--interval", type=int, default=300)
    parser.add_argument("--idle", type=float, default=15)
    parser.add_argument("--ping-every", type=float, default=3)
    parser.add_argument("--loss", type=float, default=0, help="drop this fraction of received datagrams after the channels open")
    parser.add_argument("--silence", action="store_true", help="stop PING, expect the device to close, reconnect")
    parser.add_argument("--silence-wait", type=float, default=23)
    parser.add_argument("--save", help="directory for received JPEGs")
    args = parser.parse_args()
    sys.exit(asyncio.run(run(args)))


if __name__ == "__main__":
    main()
