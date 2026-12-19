#!/usr/bin/env python3
# uart-stamp.py — print each line read from a serial port with the reading machine's clock (runs on the serial console)
#
#   ssh serial-console python3 - /dev/ttyS1 180 < uart-stamp.py      lines for 180 seconds, as "<seconds since start> <line>"
#
# The Pi 5's UART0 (GPIO 14/15) carries both the Linux console (ttyAMA0) and the bare-metal output (rpiuart0.c), so one
# clock covers "Linux reboots" -> "Unikraft prints" -> "Linux boots again" (boottime-run.sh). The time is when the
# line's last byte arrived; at 115200 baud a byte takes 87 us.
import os, sys, termios, time

dev, secs = sys.argv[1], float(sys.argv[2])
fd = os.open(dev, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
a = termios.tcgetattr(fd)
a[0] = 0                                    # iflag: raw
a[1] = 0                                    # oflag
a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
a[3] = 0                                    # lflag: no echo, not canonical
a[4] = a[5] = termios.B115200
termios.tcsetattr(fd, termios.TCSANOW, a)
termios.tcflush(fd, termios.TCIFLUSH)
t0 = time.monotonic()
print("# start %.3f (unix time on the reading machine)" % time.time(), flush=True)
buf = b""
while time.monotonic() - t0 < secs:
    try:
        d = os.read(fd, 4096)
    except BlockingIOError:
        time.sleep(0.001)
        continue
    now = time.monotonic() - t0
    buf += d
    while b"\n" in buf:
        line, buf = buf.split(b"\n", 1)
        line = line.replace(b"\r", b"").decode("utf-8", "replace")
        print("%.3f %s" % (now, line), flush=True)
if buf:
    print("%.3f %s" % (time.monotonic() - t0, buf.decode("utf-8", "replace")), flush=True)
