# Copyright (C) 2026 The Community Kingpin contributors
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#
# See the GNU General Public License for more details.
"""udprelay.py: a UDP relay on 127.0.0.1 between a client and a server that drops the server's datagram with a
download's last chunk, once. tests/README.md, "The download test".

A client talks to the relay's port, `port`, which the system picks; each client address gets a socket of its own
towards the server, so the server sees one steady peer per client. Datagrams are passed on as they come.
`drop_final_chunk` is the size of a file being downloaded: the first datagram from the server that carries the last
1 KB chunk of such a file (svc_pushdownload, tests/README.md) is dropped.
"""

import contextlib
import select
import socket
import struct
import threading

PUSHDOWNLOAD = 24  # the message number of a Kingpin chunk
CHUNK = 1024
HEADER = 8  # a datagram from the server: sequence and acknowledged sequence
CHUNK_HEADER = 15  # the message number, the size, the file's size, the download's id and the chunk's number


def final_chunk_datagram(data: bytes, file_size: int) -> bool:
    """whether the server's datagram carries the last chunk of a file of file_size bytes"""
    last = (file_size - 1) // CHUNK
    size = file_size - last * CHUNK
    pl = data[HEADER:]
    if len(pl) < CHUNK_HEADER + size or pl[0] != PUSHDOWNLOAD:
        return False
    (chunk_size,) = struct.unpack("<h", pl[1:3])
    (chunk,) = struct.unpack("<i", pl[11:15])
    return bool(chunk_size == size and chunk == last)


class Relay:
    """the relay, running on a thread of its own from start() to stop()"""

    def __init__(self, server: int) -> None:
        self.server = ("127.0.0.1", server)
        self.drop_final_chunk = 0
        self.final_chunk_dropped = 0
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._front.bind(("127.0.0.1", 0))  # bound before start() returns: a client may send at once
        self.port: int = self._front.getsockname()[1]
        self._back: dict[tuple[str, int], socket.socket] = {}  # client address -> its socket towards the server
        self._owner: dict[socket.socket, tuple[str, int]] = {}

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._thread.join(5)
        self._front.close()
        for b in self._back.values():
            b.close()

    def _receive(self, s: socket.socket) -> None:
        try:
            data, addr = s.recvfrom(65535)
        except OSError:  # a refusal for an earlier datagram: nobody listened there yet
            return
        if s is not self._front:
            if self.drop_final_chunk and final_chunk_datagram(data, self.drop_final_chunk):
                self.drop_final_chunk = 0
                self.final_chunk_dropped += 1
                return
            dest, out = self._owner[s], self._front
        else:
            if addr not in self._back:
                b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                b.bind(("127.0.0.1", 0))
                self._back[addr] = b
                self._owner[b] = addr
            dest, out = self.server, self._back[addr]
        with contextlib.suppress(OSError):
            out.sendto(data, dest)

    def _run(self) -> None:
        while not self._stop.is_set():
            ready, _, _ = select.select([self._front, *self._back.values()], [], [], 0.05)
            for s in ready:
                self._receive(s)
