"""A TCP proxy between the server and what it talks to, the fault tests break the line here instead of stopping the real database.

up passes the bytes, down closes every connection and refuses new ones, hang keeps the connections and takes new ones but carries nothing,
like a database that stopped answering.
"""
import select
import socket
import threading
import time


class FaultProxy:
    def __init__(self, port, target_port, target_host="127.0.0.1"):
        self.target = (target_host, target_port)
        self.mode = "up"
        self.lock = threading.Lock()
        self.connections = []
        self.listener = socket.create_server(("127.0.0.1", port), reuse_port=False)
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        threading.Thread(target=self.accept, daemon=True).start()

    def set(self, mode):
        with self.lock:
            self.mode = mode

            # A database that went away takes its connections with it
            if mode == "down":
                for pair in self.connections:
                    for side in pair:
                        close(side)

                self.connections.clear()

    def accept(self):
        while True:
            try:
                client, _ = self.listener.accept()
            except OSError:
                return

            with self.lock:
                mode = self.mode

            if mode == "down":
                close(client)
                continue

            if mode == "hang":
                # Held open and never read, the server waits for an answer that doesn't come
                with self.lock:
                    self.connections.append((client,))

                continue

            try:
                server = socket.create_connection(self.target, timeout=5)
            except OSError:
                close(client)
                continue

            server.settimeout(None)

            # Small messages of PostgreSQL go at once, Nagle would hold each one back for an acknowledgement and slow every query
            for side in (client, server):
                side.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

            with self.lock:
                self.connections.append((client, server))

            threading.Thread(target=self.pump, args=(client, server), daemon=True).start()

    def pump(self, client, server):
        sockets = [client, server]

        while True:
            try:
                readable, _, _ = select.select(sockets, [], [], 0.1)
            except (OSError, ValueError):
                break

            with self.lock:
                mode = self.mode

            if mode == "down":
                break

            # Hung: what was sent stays in the buffers, nothing goes across
            if mode == "hang":
                time.sleep(0.1)
                continue

            done = False

            for source in readable:
                try:
                    data = source.recv(65536)
                except OSError:
                    done = True
                    break

                if not data:
                    done = True
                    break

                try:
                    (server if source is client else client).sendall(data)
                except OSError:
                    done = True
                    break

            if done:
                break

        close(client)
        close(server)

        with self.lock:
            self.connections = [pair for pair in self.connections if client not in pair]

    def close(self):
        self.set("down")
        close(self.listener)


def close(sock):
    try:
        sock.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass

    try:
        sock.close()
    except OSError:
        pass
