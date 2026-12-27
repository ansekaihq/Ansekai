"""A mail server of a customer for the tests: with TLS and a login, and with every bad habit one may have. It stands on this machine under the name mail.test."""
import base64
import datetime
import email
import email.policy
import os
import socket
import ssl
import threading
import time

HOST = "mail.test"


def certificates(folder, name=HOST):
    """An authority of its own and a certificate for the name, the server under test trusts that authority for its test host only."""
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID

    now = datetime.datetime.now(datetime.timezone.utc)
    root_key, key = ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1())
    root_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Mail tests")])

    def signed(subject, public, extension, critical):
        return (x509.CertificateBuilder().subject_name(subject).issuer_name(root_name).public_key(public).serial_number(x509.random_serial_number())
                .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=30)).add_extension(extension, critical)
                .sign(root_key, hashes.SHA256()))

    root = signed(root_name, root_key.public_key(), x509.BasicConstraints(ca=True, path_length=None), True)
    leaf = signed(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, name)]), key.public_key(), x509.SubjectAlternativeName([x509.DNSName(name)]), False)
    pem = serialization.Encoding.PEM

    with open(os.path.join(folder, "ca.pem"), "wb") as file:
        file.write(root.public_bytes(pem))

    with open(os.path.join(folder, "mail.pem"), "wb") as file:
        file.write(key.private_bytes(pem, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()) + leaf.public_bytes(pem))

    return os.path.join(folder, "ca.pem"), os.path.join(folder, "mail.pem")


class MailServer:
    """Set `habit` to what it does wrong, everything else goes on like a good server. `refuse` maps a command to an answer, like {"RCPT": "550 5.1.1 nobody"}."""

    def __init__(self, folder, username="games", password="a secret of the customer", implicit=False, name=HOST):
        self.authority, chain = certificates(folder, name)
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(chain)
        self.username, self.password, self.implicit = username, password, implicit
        self.habit, self.refuse, self.methods = "", {}, "PLAIN LOGIN"
        self.late = False
        self.mails, self.logins, self.commands, self.connections = [], [], [], 0
        self.lock = threading.Lock()
        self.listener = socket.create_server(("127.0.0.1", 0), backlog=128)
        self.port = self.listener.getsockname()[1]
        self.open = True
        threading.Thread(target=self.accept, daemon=True).start()

    def setting(self):
        return f"{HOST},127.0.0.1:{self.port},{self.authority}"

    def close(self):
        self.open = False
        self.listener.close()

    def accept(self):
        while self.open:
            try:
                connection, _ = self.listener.accept()
            except OSError:
                return

            with self.lock:
                self.connections += 1

            threading.Thread(target=self.serve, args=(connection,), daemon=True).start()

    def serve(self, connection):
        try:
            Talk(self, connection).run()
        except (OSError, ValueError, IndexError):
            pass
        finally:
            try:
                connection.close()
            except OSError:
                pass

    def wait(self, count=1, seconds=15):
        ending = time.time() + seconds

        while time.time() < ending and len(self.mails) < count:
            time.sleep(0.05)

        with self.lock:
            return list(self.mails)


class Talk:
    def __init__(self, server, connection):
        self.server, self.connection, self.secure, self.logged_in = server, connection, False, False
        self.buffer = b""
        connection.settimeout(400)

    def say(self, text):
        self.connection.sendall(text.encode() + b"\r\n")

    def line(self):
        while b"\n" not in self.buffer:
            data = self.connection.recv(65536)

            if not data:
                raise ValueError("gone")

            self.buffer += data

        line, self.buffer = self.buffer.split(b"\n", 1)

        return line.rstrip(b"\r").decode(errors="replace")

    def start_tls(self):
        self.connection = self.server.context.wrap_socket(self.connection, server_side=True)
        self.secure, self.buffer = True, b""

    def flood(self, text):
        while True:
            self.connection.sendall((text + "\r\n").encode() * 500)

    def drip(self, text):
        for sign in text * 1000:
            self.connection.sendall(sign.encode())
            time.sleep(0.5)

    def habit(self, name):
        """Does the server do this now? It may not come back from it."""
        if self.server.habit != name:
            return False

        kind = name.split(" ")[0]

        if kind == "silent":
            time.sleep(400)
        elif kind == "flood":
            self.flood("250-and more")
        elif kind == "drip":
            self.drip("250-slow\r\n")
        elif kind == "gone":
            raise ValueError("gone")

        return True

    def run(self):
        server = self.server

        if server.implicit:
            self.start_tls()

        for habit in ("silent greeting", "flood greeting", "drip greeting", "gone greeting"):
            self.habit(habit)

        self.say(server.refuse.get("GREETING", "235 hi\r\n235x hidden\r\n220 mail.test ready" if server.habit == "235 greeting" else "220 mail.test ready"))
        sender = recipient = None
        kept = 0

        while True:
            command = self.line()
            verb = command.split(" ")[0].upper()

            with server.lock:
                server.commands.append(("tls " if self.secure else "plain ") + (verb if verb == "AUTH" else command))

            for kind in ("silent", "flood", "drip", "gone"):
                self.habit(f"{kind} {verb.lower()}")

            # Two ways to say that a connection had enough mails
            if verb == "MAIL" and server.habit == "421 after two" and kept == 2:
                self.say("421 4.7.0 Too many mails in one connection")
                return

            # Only who takes mail from everybody does it without a login
            if verb == "MAIL" and server.habit == "honest" and not self.logged_in:
                self.say("530 5.7.0 Authentication required")
                continue

            if verb == "RCPT" and server.habit == "slow refusals":
                time.sleep(11)

            if verb in server.refuse:
                self.say(server.refuse[verb])
                continue

            if verb == "EHLO":
                lines = ["mail.test", "8BITMIME", "SIZE 1000000"]
                lines += ["STARTTLS"] if not self.secure and server.habit != "no tls" else []
                lines += [f"AUTH {server.methods}"] if server.methods and (self.secure or server.habit == "no tls") else []
                self.say("\r\n".join(f"250{'-' if index + 1 < len(lines) else ' '}{line}" for index, line in enumerate(lines)))
            elif verb == "STARTTLS":
                # Answers that somebody in the middle puts in front of the TLS must not count behind it
                self.say("220 go on" + ("\r\n250-mail.test\r\n250 AUTH PLAIN\r\n235 you are in" if server.habit == "answers before tls" else ""))
                self.start_tls()
            elif verb == "AUTH":
                self.login(command)
            elif verb == "MAIL":
                sender = command[command.index("<") + 1:command.index(">")]
                self.say("250 OK")
            elif verb == "RCPT":
                recipient = command[command.index("<") + 1:command.index(">")]
                self.say("250 OK")
            elif verb == "DATA":
                self.say("354 go on")
                self.text(sender, recipient)
                kept += 1

                if server.habit == "one mail":
                    time.sleep(0.002)
                    raise ValueError("gone")
            elif verb == "QUIT":
                self.say("221 bye")
                return
            else:
                self.say("250 OK")

    def login(self, command):
        words = command.split(" ")

        def decoded(text):
            return base64.b64decode(text).decode()

        if words[1].upper() == "PLAIN":
            if len(words) < 3:
                self.say("334 ")
                words.append(self.line())

            _, username, password = decoded(words[2]).split("\0")
        else:
            if len(words) < 3:
                self.say("334 VXNlcm5hbWU6")
                words.append(self.line())

            username = decoded(words[2])
            self.say("334 UGFzc3dvcmQ6")
            password = decoded(self.line())

        with self.server.lock:
            self.server.logins.append((username, password))

        if self.server.habit == "gone password":
            raise ValueError("gone")

        if "LOGIN" in self.server.refuse:
            self.say(self.server.refuse["LOGIN"])
        elif (username, password) != (self.server.username, self.server.password):
            self.say("535 5.7.8 wrong")
        else:
            self.logged_in = True
            self.say("235 2.7.0 you are in")

    def text(self, sender, recipient):
        while b"\r\n.\r\n" not in self.buffer:
            data = self.connection.recv(65536)

            if not data:
                raise ValueError("gone")

            self.buffer += data

        data, self.buffer = self.buffer.split(b"\r\n.\r\n", 1)

        if self.server.habit == "gone text":
            raise ValueError("gone")

        self.habit("silent text")

        if self.server.habit == "takes its time":
            time.sleep(1.5)

        if self.server.habit == "slow text":
            time.sleep(35)

        # Its answer comes after everybody gave up, the next mail must not take it for its own
        if self.server.habit == "late text" and not self.server.late:
            self.server.late = True
            time.sleep(125)
            self.say("554 spam")

            with self.server.lock:
                self.server.mails.append({"to": "late"})

            return

        if "TEXT" in self.server.refuse:
            self.say(self.server.refuse["TEXT"])
            return

        message = email.message_from_bytes(data.replace(b"\r\n..", b"\r\n."), policy=email.policy.default)

        with self.server.lock:
            self.server.mails.append({"from": sender, "to": recipient, "subject": str(message["Subject"]), "message": message, "raw": data, "logged_in": self.logged_in})

        self.say("250 2.0.0 kept")
