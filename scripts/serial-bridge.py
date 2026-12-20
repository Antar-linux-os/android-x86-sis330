#!/usr/bin/env python3
"""Bridge qemu's serial socket to files, over a single connection.

qemu's socket serial backend accepts one client. A separate reader and writer
each connecting to it deadlocks the second one, which is what made an earlier
probe hang for fifteen minutes and return nothing. So one process holds the
connection: it appends everything the guest prints to serial.log, and sends
whatever appears in serial.cmd, so the test can type into the guest's console
shell while still capturing its output.

usage: serial-bridge.py <socket path> <output directory>
"""
import os
import socket
import sys
import threading
import time


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sock_path, out_dir = sys.argv[1], sys.argv[2]
    log_path = os.path.join(out_dir, "serial.log")
    cmd_path = os.path.join(out_dir, "serial.cmd")

    with open(cmd_path, "w"):
        pass

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    for _ in range(300):
        try:
            sock.connect(sock_path)
            break
        except OSError:
            time.sleep(0.1)
    else:
        sys.exit("serial-bridge: could not connect to " + sock_path)

    def reader():
        with open(log_path, "ab", buffering=0) as log:
            while True:
                try:
                    chunk = sock.recv(65536)
                except OSError:
                    return
                if not chunk:
                    return
                log.write(chunk)

    threading.Thread(target=reader, daemon=True).start()

    position = 0
    while True:
        try:
            with open(cmd_path) as f:
                f.seek(position)
                data = f.read()
                position = f.tell()
            if data:
                sock.sendall(data.encode())
        except OSError:
            pass
        except FileNotFoundError:
            pass
        time.sleep(0.2)


if __name__ == "__main__":
    main()
