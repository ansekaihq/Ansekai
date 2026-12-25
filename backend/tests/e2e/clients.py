"""Clients of the game connections: sealed TCP and UDP links, the WebSocket and the quantum safe key exchange."""
import base64
from datetime import datetime, timezone
import ctypes
import email
import email.policy
import hashlib
import hmac
import http.client
import http.server
import json
import os
import re
import socket
import shutil
import socketserver
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.mlkem import MLKEM768PrivateKey, MLKEM1024PrivateKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM, AESGCMSIV, ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

from harness import *  # noqa: F401,F403


def aead_for(encryption, key):
    if encryption == "chacha20_poly1305":
        return ChaCha20Poly1305(key)

    if encryption == "aes_256_gcm":
        return AESGCM(key)

    if encryption == "aes_128_gcm":
        return AESGCM(key[:16])

    if encryption == "aes_256_gcm_siv":
        return AESGCMSIV(key)

    if encryption == "aes_128_gcm_siv":
        return AESGCMSIV(key[:16])

    return Aria(key)


class Aria:
    """The test client has no ARIA, so it asks libcrypto directly."""

    library = ctypes.CDLL("libcrypto.so.3")

    def __init__(self, key):
        self.key = key
        self.library.EVP_CIPHER_fetch.restype = ctypes.c_void_p
        self.library.EVP_CIPHER_fetch.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        self.library.EVP_CIPHER_CTX_new.restype = ctypes.c_void_p
        self.library.EVP_EncryptInit_ex.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        self.library.EVP_DecryptInit_ex.argtypes = self.library.EVP_EncryptInit_ex.argtypes
        update = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
        self.library.EVP_EncryptUpdate.argtypes = update
        self.library.EVP_DecryptUpdate.argtypes = update
        final = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_int)]
        self.library.EVP_EncryptFinal_ex.argtypes = final
        self.library.EVP_DecryptFinal_ex.argtypes = final
        self.library.EVP_CIPHER_CTX_ctrl.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
        self.library.EVP_CIPHER_CTX_free.argtypes = [ctypes.c_void_p]
        self.cipher = self.library.EVP_CIPHER_fetch(None, b"ARIA-256-GCM", None)

    def encrypt(self, nonce, data, aad):
        context = self.library.EVP_CIPHER_CTX_new()
        size = ctypes.c_int()
        out = ctypes.create_string_buffer(len(data))
        tag = ctypes.create_string_buffer(16)
        self.library.EVP_EncryptInit_ex(context, self.cipher, None, self.key, nonce)
        self.library.EVP_EncryptUpdate(context, None, ctypes.byref(size), aad, len(aad))
        self.library.EVP_EncryptUpdate(context, out, ctypes.byref(size), data, len(data))
        self.library.EVP_EncryptFinal_ex(context, tag, ctypes.byref(size))
        self.library.EVP_CIPHER_CTX_ctrl(context, 0x10, 16, tag)
        self.library.EVP_CIPHER_CTX_free(context)

        return out.raw + tag.raw

    def decrypt(self, nonce, sealed, aad):
        context = self.library.EVP_CIPHER_CTX_new()
        size = ctypes.c_int()
        out = ctypes.create_string_buffer(len(sealed))
        self.library.EVP_DecryptInit_ex(context, self.cipher, None, self.key, nonce)
        self.library.EVP_CIPHER_CTX_ctrl(context, 0x11, 16, ctypes.create_string_buffer(sealed[-16:], 16))
        self.library.EVP_DecryptUpdate(context, None, ctypes.byref(size), aad, len(aad))
        self.library.EVP_DecryptUpdate(context, out, ctypes.byref(size), sealed[:-16], len(sealed) - 16)
        written = size.value
        status = self.library.EVP_DecryptFinal_ex(context, out, ctypes.byref(size))
        self.library.EVP_CIPHER_CTX_free(context)
        check(status == 1, "aria tag")

        return out.raw[:written]


class Link:
    """A game client of the Self protocol, it talks like an SDK would."""

    def __init__(self, session):
        self.id = bytes.fromhex(session["sessionId"])
        self.key = bytes.fromhex(session["key"])
        self.aead = aead_for(session["encryption"], self.key)
        self.counter = 0
        self.message = 0
        self.pushes = []

    def seal(self, kind, message_id, text, counter=None):
        self.counter = self.counter + 1 if counter is None else counter
        header = bytes([1]) + self.id + struct.pack(">Q", self.counter)
        nonce = b"\x00" * 4 + struct.pack(">Q", self.counter)

        return header + self.aead.encrypt(nonce, bytes([kind]) + struct.pack(">I", message_id) + text.encode(), header)

    def unseal(self, packet):
        header = packet[:25]
        message = self.aead.decrypt(b"\x01" + b"\x00" * 3 + header[17:25], packet[25:], header)
        check(message[0] in (2, 3, 4), "server sends a response, a push or a probe")

        # A probe to an address the session didn't come from yet: like an SDK, its body goes back and the address gets everything
        if message[0] == 4:
            self.counter += 1
            back = bytes([1]) + self.id + struct.pack(">Q", self.counter)
            self.send(back + self.aead.encrypt(b"\x00" * 4 + struct.pack(">Q", self.counter), bytes([5]) + b"\x00" * 4 + message[5:], back))

            return 0, None

        if message[0] == 3:
            check(message[1:5] == b"\x00" * 4, "a push has no id")
            self.pushes.append(json.loads(message[5:]))

            return 0, None

        return struct.unpack(">I", message[1:5])[0], json.loads(message[5:])

    def request(self, method, params=None, token=None):
        self.message += 1

        return self.message, json.dumps({"method": method, "params": params or {}, "token": token})


class UdpLink(Link):
    def __init__(self, session):
        super().__init__(session)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.connect(("127.0.0.1", UDP_PORT))
        self.socket.settimeout(0.25)

    def send(self, packet):
        self.socket.send(packet)

    def receive(self):
        return self.unseal(self.socket.recv(2048))

    def call(self, method, params=None, token=None):
        return self.exchange(*self.request(method, params, token))

    def ask(self):
        """What an SDK sends to learn whether the server hears it, no object and so no call."""
        message_id, text = self.request("none")
        return self.exchange(message_id, b"[]" if isinstance(text, bytes) else "[]")

    def exchange(self, message_id, text):
        for _ in range(40):
            self.send(self.seal(1, message_id, text))

            try:
                answer_id, answer = self.receive()
            except TimeoutError:
                continue

            if answer_id == message_id:
                return answer

        check(False, "udp answers")

    def wait_push(self):
        for _ in range(40):
            if self.pushes:
                return self.pushes.pop(0)

            try:
                self.receive()
            except TimeoutError:
                continue

        check(False, "udp push arrives")


class TcpLink(Link):
    def __init__(self, session):
        super().__init__(session)
        self.socket = socket.create_connection(("127.0.0.1", TCP_PORT), timeout=5)

    def send(self, packet):
        self.socket.sendall(struct.pack(">I", len(packet)) + packet)

    def read(self, size):
        data = b""

        while len(data) < size:
            chunk = self.socket.recv(size - len(data))

            if not chunk:
                return b""

            data += chunk

        return data

    def receive(self):
        return self.unseal(self.read(struct.unpack(">I", self.read(4))[0]))

    def call(self, method, params=None, token=None):
        message_id, text = self.request(method, params, token)
        self.send(self.seal(1, message_id, text))

        while True:
            answer_id, answer = self.receive()

            if answer_id == message_id:
                return answer

    def wait_push(self):
        while not self.pushes:
            self.receive()

        return self.pushes.pop(0)


class Socket:
    """A WebSocket client, it masks its frames like a browser."""

    def __init__(self, key, port=None, wrap=False, module=None, ticket=None):
        self.socket = socket.create_connection(("127.0.0.1", port or PORT), timeout=5)

        if wrap:
            context = ssl.create_default_context()
            context.check_hostname = False
            context.verify_mode = ssl.CERT_NONE
            self.socket = context.wrap_socket(self.socket)

        self.next_id = 0
        self.events = []
        self.buffer = b""
        self.client_key = base64.b64encode(os.urandom(16)).decode()
        target = f"/api/socket?ticket={ticket}" if ticket else f"/api/socket?key={key}" + (f"&module={module}" if module else "")
        self.socket.sendall((f"GET {target} HTTP/1.1\r\nHost: game\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                             f"Sec-WebSocket-Key: {self.client_key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())

        while b"\r\n\r\n" not in self.buffer:
            chunk = self.socket.recv(4096)

            if not chunk:
                break

            self.buffer += chunk

        head, _, self.buffer = self.buffer.partition(b"\r\n\r\n")
        self.status = int(head.split(b" ")[1]) if head else 0
        self.head = head.decode()

    def frame(self, opcode, payload, last=True, masked=True):
        size = len(payload)
        first = bytes([(0x80 if last else 0) | opcode])
        mask_bit = 0x80 if masked else 0

        if size < 126:
            length = bytes([mask_bit | size])
        elif size < 65536:
            length = bytes([mask_bit | 126]) + struct.pack(">H", size)
        else:
            length = bytes([mask_bit | 127]) + struct.pack(">Q", size)

        if not masked:
            return first + length + payload

        mask = os.urandom(4)

        return first + length + mask + bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload))

    def read(self, size):
        while len(self.buffer) < size:
            chunk = self.socket.recv(65536)

            if not chunk:
                raise ConnectionError("socket closed")

            self.buffer += chunk

        data, self.buffer = self.buffer[:size], self.buffer[size:]

        return data

    def read_frame(self):
        first, second = self.read(2)
        size = second & 0x7f

        if size == 126:
            size = struct.unpack(">H", self.read(2))[0]
        elif size == 127:
            size = struct.unpack(">Q", self.read(8))[0]

        return first & 0x0f, self.read(size)

    def read_text(self):
        while True:
            opcode, payload = self.read_frame()

            if opcode == 1:
                return json.loads(payload)

            check(opcode in (9, 10), f"unexpected frame {opcode}")

    def call(self, method, params=None, token=None):
        self.next_id += 1
        self.socket.sendall(self.frame(1, json.dumps({"id": self.next_id, "method": method, "params": params or {}, "token": token}).encode()))

        while True:
            message = self.read_text()

            if "event" in message:
                self.events.append(message)
            elif message["id"] == self.next_id:
                return message["reply"]

    def wait_event(self):
        return self.events.pop(0) if self.events else self.read_text()

    def quiet(self, seconds=0.2):
        self.socket.settimeout(seconds)

        try:
            return self.read_frame()[0] is None
        except TimeoutError:
            return True
        finally:
            self.socket.settimeout(5)

    def closed(self):
        try:
            while True:
                if self.read_frame()[0] == 8:
                    return True
        except (ConnectionError, TimeoutError):
            return True


def open_link(key, body=None):
    status, _, text = call("POST", "/api/link/session", body or {}, extra=key, base=SECURE_BASE)
    check(status == 201, f"open a link, got {status} {text}")

    return json.loads(text)


class CliKem:
    """ML-KEM-512 isn't in the test client, the openssl tool holds the private key."""

    def __init__(self, folder, algorithm, public_size):
        self.key = f"{folder}/{algorithm}.pem"
        self.folder = folder
        subprocess.run(["openssl", "genpkey", "-algorithm", algorithm, "-out", self.key], check=True, stderr=subprocess.DEVNULL)
        der = subprocess.run(["openssl", "pkey", "-in", self.key, "-pubout", "-outform", "DER"], check=True, capture_output=True).stdout
        self.public = der[-public_size:]

    def decapsulate(self, ciphertext):
        with open(f"{self.folder}/wrapped", "wb") as file:
            file.write(ciphertext)

        subprocess.run(["openssl", "pkeyutl", "-decap", "-inkey", self.key, "-in", f"{self.folder}/wrapped", "-out", f"{self.folder}/secret"],
                       check=True, stderr=subprocess.DEVNULL)

        with open(f"{self.folder}/secret", "rb") as file:
            return file.read()


def kem_link(key, private, public):
    session = open_link(key, {"publicKey": public.hex()})
    secret = private(bytes.fromhex(session["ciphertext"]))
    derived = HKDF(algorithm=SHA256(), length=32, salt=bytes.fromhex(session["key"]), info=b"ansekai link key").derive(secret)

    return {**session, "key": derived.hex()}


def set_limits(owner, game_id, **limits):
    body = {"gameId": game_id, "module": "auth", "limits": {"rules": [], "allow": [], "block": [], **limits}}
    status, _, text = call("POST", "/api/game/limits", body, cookie=owner)
    check(status == 200, f"save limits, got {status} {text}")


def rule(scope, window, requests, block):
    return {"scope": scope, "windowSeconds": window, "maxRequests": requests, "blockSeconds": block}


def udp_from(source, session):
    link = UdpLink(session)
    link.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    link.socket.bind((source, 0))
    link.socket.connect(("127.0.0.1", UDP_PORT))
    link.socket.settimeout(0.25)

    return link
