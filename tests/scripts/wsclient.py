"""Маленький клиент WebSocket поверх TLS для тестов приёмника: как устройство, только на компьютере.

Свой, а не из приёмника: так тест проверяет приёмник по протоколу, а не по его же коду.
"""

from __future__ import annotations

import base64
import os
import socket
import ssl
import struct


class Closed(Exception):
    """Приёмник закрыл соединение."""


class Client:
    def __init__(self, port: int, path: str = "/device", timeout: float = 5) -> None:
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        # Сертификат приёмника самоподписанный: тест сверяет его отпечаток сам, как устройство
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE
        raw = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        self.sock = context.wrap_socket(raw)
        self.peer_cert = self.sock.getpeercert(binary_form=True)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall(
            f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode()
        )
        response = b""
        while b"\r\n\r\n" not in response:
            chunk = self.sock.recv(1024)
            if not chunk:
                raise Closed("нет ответа на переход к WebSocket")
            response += chunk
        self.status = int(response.split(b" ", 2)[1])
        self.buffer = response.split(b"\r\n\r\n", 1)[1]

    def _read(self, n: int) -> bytes:
        while len(self.buffer) < n:
            try:
                chunk = self.sock.recv(4096)
            except (ConnectionError, ssl.SSLError) as error:
                raise Closed(str(error)) from error
            if not chunk:
                raise Closed("соединение закрыто")
            self.buffer += chunk
        data, self.buffer = self.buffer[:n], self.buffer[n:]
        return data

    def send_frame(self, opcode: int, payload: bytes, fin: bool = True) -> None:
        mask = os.urandom(4)
        header = bytes([(0x80 if fin else 0) | opcode])
        if len(payload) < 126:
            header += bytes([0x80 | len(payload)])
        elif len(payload) < 65536:
            header += bytes([0x80 | 126]) + struct.pack(">H", len(payload))
        else:
            header += bytes([0x80 | 127]) + struct.pack(">Q", len(payload))
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(header + mask + masked)

    def send(self, payload: bytes) -> None:
        self.send_frame(0x2, payload)

    def recv_frame(self) -> tuple[int, bytes]:
        first, second = self._read(2)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack(">H", self._read(2))[0]
        elif length == 127:
            length = struct.unpack(">Q", self._read(8))[0]
        return first & 0x0F, self._read(length)

    def recv(self) -> bytes:
        """Следующее двоичное сообщение; закрытие соединения поднимает Closed."""
        while True:
            opcode, payload = self.recv_frame()
            if opcode == 0x8:
                raise Closed(f"закрыто приёмником: {payload[:2].hex()}")
            if opcode == 0x2:
                return payload

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass
