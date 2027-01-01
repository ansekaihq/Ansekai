"""The base of every run: ports, the fake Google and mail server, the calls of the panel and the servers of the network."""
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



# Runs side by side each take a slot of their own: ports a hundred apart, and databases with the number at their end
SLOT = int(os.environ.get("E2E_SLOT", "0"))


SUFFIX = f"_{SLOT}" if SLOT else ""


PORT = 4100 + 100 * SLOT


GOOGLE_PORT = PORT + 1


TLS_PORT = PORT + 2


TCP_PORT = PORT + 3


UDP_PORT = PORT + 4


GOSSIP_PORT = PORT + 5


SMTP_PORT = PORT + 6  # A mail server of the tests, it keeps every mail it gets


PEER_PORT = PORT + 7  # Members call each other here over TCP and QUIC


PADDLE_PORT = PORT + 8  # A Paddle of the tests, payments never reach the real one


DATABASE_PROXY_PORT = PORT + 17  # The server reaches PostgreSQL through a proxy that the fault tests break


SCYLLA_PROXY_PORT = PORT + 18  # And ScyllaDB the same way


proxies = {}  # The proxies of the run by name, database and scylla


SCYLLA_PORT = int(os.environ.get("E2E_SCYLLA_PORT", "9142"))


SCYLLA_CONTAINER = os.environ.get("E2E_SCYLLA_CONTAINER", "ansekai-scylla-dev")  # Usage of the network lives in this ScyllaDB


SCYLLA_KEYSPACE = f"ansekai_test{SUFFIX}"


WITH_SCYLLA = not os.environ.get("E2E_NO_SCYLLA")  # Without it the servers share usage over the main and keep logs for themselves, test_network needs it


SLOWER = float(os.environ.get("E2E_SLOWER", "1"))  # A server built with a sanitizer runs a few times slower, a time it must keep grows by this


BASE = f"http://127.0.0.1:{PORT}"


SECURE_BASE = f"https://127.0.0.1:{TLS_PORT}"


PUBLIC = "http://public.test"
# Caddy and the panel of a server send it with the visitor they name, a test speaks for the panel of this machine unless it names another visitor
FRONTEND_SECRET = "test-frontend-secret"
SETUP_TOKEN = "test-setup-token"  # install.sh prints one, the setup of the main asks for it
PANEL = {"X-Ansekai-Frontend": FRONTEND_SECRET, "X-Ansekai-Client": "127.0.0.1"}


SECRET_KEY = os.path.join(tempfile.gettempdir(), f"ansekai-e2e-secret{SUFFIX}.key")  # The secrets of site_settings are locked with it


MAIN_NAME = BASE  # The others reach the main of the tests here, a member is known by the address it is reached at


DATABASE = f"ansekai_test{SUFFIX}"


ADMIN = ["-h", "localhost", "-U", "postgres"]


CLIENT_ID = "test-client"


google_claims = {}


def jwt(claims):
    payload = base64.urlsafe_b64encode(json.dumps(claims).encode()).rstrip(b"=").decode()
    return f"e30.{payload}.signature"


def b64url_encode(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


# The key the fake Google signs the ID tokens of players with, made on the first use
GOOGLE_KID = "test-key"
google_keys = {}
google_key_fetches = []


def google_key(name=GOOGLE_KID):
    from cryptography.hazmat.primitives.asymmetric import rsa

    if name not in google_keys:
        google_keys[name] = rsa.generate_private_key(public_exponent=65537, key_size=2048)

    return google_keys[name]


def google_id_token(claims, kid=GOOGLE_KID, signer=None, alg="RS256"):
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import padding

    header = b64url_encode(json.dumps({"alg": alg, "kid": kid, "typ": "JWT"}).encode())
    payload = b64url_encode(json.dumps(claims).encode())
    signature = (signer or google_key()).sign(f"{header}.{payload}".encode(), padding.PKCS1v15(), hashes.SHA256())
    return f"{header}.{payload}.{b64url_encode(signature)}"


def google_certs():
    keys = []

    for name in [GOOGLE_KID]:
        numbers = google_key(name).public_key().public_numbers()
        keys.append({"kty": "RSA", "alg": "RS256", "use": "sig", "kid": name,
                     "n": b64url_encode(numbers.n.to_bytes((numbers.n.bit_length() + 7) // 8, "big")),
                     "e": b64url_encode(numbers.e.to_bytes(3, "big"))})

    return json.dumps({"keys": keys}).encode()


mails = []


mails_lock = threading.Lock()


class FakeSmtp(socketserver.StreamRequestHandler):
    """Speaks just enough SMTP for curl and keeps what arrives."""

    def reply(self, line):
        self.wfile.write(line.encode() + b"\r\n")

    def handle(self):
        self.reply("220 tests")
        recipients = []

        while True:
            line = self.rfile.readline()

            if not line:
                return

            command = line.decode(errors="replace").strip()
            verb = command.split(" ")[0].upper()

            if verb in ("EHLO", "HELO"):
                self.wfile.write(b"250-tests\r\n250 8BITMIME\r\n")
            elif verb == "RCPT":
                recipients.append(command.split("<", 1)[1].rstrip(">"))
                self.reply("250 OK")
            elif verb == "DATA":
                self.reply("354 go on")
                data = b""

                while not data.endswith(b"\r\n.\r\n"):
                    data += self.rfile.readline()

                message = email.message_from_bytes(data[:-5], policy=email.policy.default)

                with mails_lock:
                    mails.append({"to": recipients[:], "kind": message["X-Ansekai-Mail"], "subject": str(message["Subject"]), "message": message})

                recipients.clear()
                self.reply("250 kept")
            elif verb == "QUIT":
                self.reply("221 bye")
                return
            else:
                self.reply("250 OK")


def mail_to(address, kind, seconds=10):
    # The outbox is read every few seconds, a mail takes a moment
    ending = time.time() + seconds

    while time.time() < ending:
        with mails_lock:
            found = [mail for mail in mails if address in mail["to"] and mail["kind"] == kind]

        if found:
            return found[-1]

        time.sleep(0.2)

    return None


def mail_text(mail):
    return mail["message"].get_body(preferencelist=("plain",)).get_content()


# The heartbeats the main sent to the fake server, like an outside service would count them
heartbeats = []


class FakeGoogle(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/heartbeat"):
            heartbeats.append(self.path)

        if self.path == "/certs":
            google_key_fetches.append(time.time())
            body = google_certs()
            self.send_response(200)
            self.send_header("Cache-Control", "public, max-age=3600")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        self.send_response(200)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_POST(self):
        form = urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode())

        if form.get("code") != ["good"] or form.get("client_secret") != ["test-secret"]:
            self.send_response(400)
            self.end_headers()
            return

        body = json.dumps({"id_token": jwt(google_claims)}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


opener = urllib.request.build_opener(NoRedirect)


tls_context = ssl.create_default_context()


tls_context.check_hostname = False


tls_context.verify_mode = ssl.CERT_NONE


def raw_call(method, path, body=b"", headers=None):
    """A request with a body as it is, for bytes and for what no JSON writer makes."""
    connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=30)

    try:
        connection.request(method, path, body or None, {**PANEL, **(headers or {})})
        response = connection.getresponse()

        return response.status, response.headers, response.read()
    finally:
        connection.close()


def call(method, path, body=None, cookie=None, content_type="application/json", extra=None, base=BASE):
    data = json.dumps(body).encode() if body is not None else (b"" if method == "POST" else None)
    headers = {}

    if data is not None and content_type:
        headers["Content-Type"] = content_type

    if cookie:
        headers["Cookie"] = cookie

    # The panel of this machine by default: its secret and this machine as the visitor
    headers.update(PANEL)
    headers.update(extra or {})

    request = urllib.request.Request(base + path, data=data, method=method, headers=headers)
    active = urllib.request.build_opener(NoRedirect, urllib.request.HTTPSHandler(context=tls_context)) if base == SECURE_BASE else opener

    try:
        response = active.open(request, timeout=5)
    except urllib.error.HTTPError as error:
        response = error
    except (TimeoutError, http.client.RemoteDisconnected, ConnectionResetError, urllib.error.URLError):
        dump_stacks(f"{method} {path}")
        raise

    text = response.read().decode()

    return response.status if hasattr(response, "status") else response.code, response.headers, text


def session_cookie(headers):
    for value in headers.get_all("Set-Cookie") or []:
        match = re.match(r"(ansekai_session=[0-9a-f]+);", value)

        if match:
            return match.group(1)


# The test that runs now, a failure names it
running = {"test": ""}

# The main server of the run, the soak reads its memory and descriptors
server_process = {}


# A request that got no answer: what every thread of the server waits on, taken with gdb before the run ends and the server with it
# Once a run, the first one tells the most
def dump_stacks(what):
    if server_process.get("dumped") or not server_process.get("pid") or not shutil.which("gdb"):
        return

    server_process["dumped"] = True
    path = os.path.join(os.environ.get("E2E_STACKS") or tempfile.gettempdir(), f"ansekai-stacks-{server_process['pid']}.txt")
    taken = subprocess.run(["gdb", "-p", str(server_process["pid"]), "-batch", "-ex", "set pagination off", "-ex", "thread apply all bt"],
                           capture_output=True, text=True, timeout=120)

    with open(path, "w") as file:
        file.write(f"{running['test']}: {what} got no answer\n\n{taken.stdout}\n{taken.stderr}")

    print(f"no answer to {what}, the threads of the server are in {path}", flush=True)


def check(condition, name):
    if not condition:
        print(f"FAILED in {running['test']}: {name}" if running["test"] else f"FAILED: {name}")
        sys.exit(1)


def wait_for_server(port=PORT):
    # Every migration runs on an empty database first, a busy machine needs a while for them. An answer counts and not a connection: the port of a
    # server that just ended takes one for a few milliseconds more
    for _ in range(1200):
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=2)

        try:
            connection.request("GET", "/api/hello")
            connection.getresponse().read()
            return
        except (OSError, http.client.HTTPException):
            time.sleep(0.05)
        finally:
            connection.close()

    check(False, "server starts")


def code_mails(address, kind):
    with mails_lock:
        return [mail for mail in mails if address in mail["to"] and mail["kind"] == kind]


def new_code(address, kind, before, seconds=10):
    # The code of a mail that came after the step, older codes of the same address don't count
    ending = time.time() + seconds

    while time.time() < ending:
        found = code_mails(address, kind)

        if len(found) > before:
            return re.search(r"\b([2-9A-HJ-NP-Z]{4} [2-9A-HJ-NP-Z]{4})\b", mail_text(found[-1])).group(1).replace(" ", "")

        time.sleep(0.1)

    # Where it stands: not in line, waiting, taken by a sender that didn't come back, or held by a connection that waits for something
    line = main_sql(f"SELECT string_agg(format('%s attempts %s sent %s next %s error %s', template, attempts, sent_at, next_at, last_error), ' | ') FROM mail_outbox WHERE to_address = '{address}'")
    waiting = main_sql("SELECT count(*) FROM mail_outbox WHERE sent_at IS NULL")
    busy = main_sql("SELECT string_agg(format('%s %s %s %s', state, now() - xact_start, wait_event, left(query, 80)), ' | ') FROM pg_stat_activity WHERE datname = current_database() AND state <> 'idle' AND pid <> pg_backend_pid()")
    check(False, f"a {kind} reaches {address}, at {main_sql('SELECT now()')} its mails are: {line or 'none'}; {waiting} wait in all; connections at work: {busy or 'none'}")


def with_code(path, body, kind, extra=None, base=BASE):
    """A step that mails a code and the step that takes it, the way the panel goes through them."""
    address = str(body.get("email", "")).lower()
    before = len(code_mails(address, kind))
    status, headers, text = call("POST", path, body, extra=extra, base=base)

    if status != 202 or "code" not in json.loads(text or "{}"):
        return status, headers, text

    ticket = json.loads(text)["code"]["ticket"]

    return call("POST", path + "/code", {"ticket": ticket, "code": new_code(address, kind, before)}, extra=extra, base=base)


def sign_up(body, extra=None, base=BASE):
    # The panel ticks the box of the terms, a test that leaves it out says so
    return with_code("/api/auth/register", {"acceptTerms": True, **body}, "sign_up_code", extra, base)


def sign_in(body, extra=None, base=BASE):
    return with_code("/api/auth/login", body, "sign_in_code", extra, base)


signed_up = {}  # Emails with an account and the test that made it


def new_account(email):
    # The suites run one after another on one server: a second sign up with an email gets no code, its owner hears that it has an account
    check(email not in signed_up, f"{email} is new, {signed_up.get(email)} made an account with it")
    signed_up[email] = running["test"]
    status, headers, text = sign_up({"email": email, "password": "a good password"})
    check(status == 201, f"register for games, got {status} {text}")

    return session_cookie(headers)


def give_plan(cookie, plan):
    # Payments live on a page of the frontend, a test gives the plan the way the admin of the server does
    user = json.loads(call("GET", "/api/auth/me", cookie=cookie)[2])["user"]["id"]
    subprocess.run(["psql", *ADMIN, DATABASE, "-c", f"UPDATE users SET plan = '{plan}', account_revision = account_revision + 1 WHERE id = '{user}'"],
                   check=True, capture_output=True)
    return 200


def create_game(cookie, name):
    return call("POST", "/api/games", {"name": name}, cookie=cookie)


def game_detail(cookie, game_id):
    return json.loads(call("GET", f"/api/game?id={game_id}", cookie=cookie)[2])["game"]


def set_auth(owner, game_id, **settings):
    body = {"gameId": game_id, "module": "auth", "mode": "http", "delivery": "reliable", "encryption": "chacha20_poly1305", "keyExchange": "tls", **settings}
    check(call("POST", "/api/game/module", body, cookie=owner)[0] == 200, "save auth settings")


def sql_count(text):
    return subprocess.run(["psql", *ADMIN, DATABASE, "-Atc", text], check=True, capture_output=True, text=True).stdout.strip()


NODE_DATABASES = [f"ansekai_test{SUFFIX}_node{number}" for number in (1, 2, 3)]


server_environment = {}

# Nodes the tests started, a test that fails stops the run before it stops them
nodes = []


def stop_nodes():
    for process in nodes:
        if process.poll() is None:
            process.terminate()
            process.wait()

    nodes.clear()


class Names:
    """Names that lead where the test says, for the servers that start with it. A name server gives other addresses from one minute to the next, and glibc reads
    /etc/hosts anew for every name: a container of CI lets root write its own, anybody else gives the servers a file of their own in its place."""

    def __init__(self):
        self.names = {}
        self.own = None  # What stood in the real file
        self.before = []  # The command in front of the one of a server

        if os.geteuid() == 0:
            self.path = "/etc/hosts"

            with open(self.path) as file:
                self.own = file.read()
        else:
            handle, self.path = tempfile.mkstemp(prefix="ansekai-e2e-hosts-")
            os.close(handle)
            self.before = ["unshare", "--user", "--map-root-user", "--mount", "sh", "-c", 'mount --bind "$0" /etc/hosts && exec "$@"', self.path]

        self.write()

    def write(self):
        lines = "".join(f"{ip} {name}\n" for name, ip in self.names.items())

        # In place, the servers have the file itself and not its name
        with open(self.path, "r+") as file:
            file.write((self.own or "127.0.0.1 localhost\n") + lines)
            file.truncate()

    def lead(self, name, ip):
        self.names[name] = ip
        self.write()

    def close(self):
        if self.own is None:
            os.unlink(self.path)
        else:
            self.names = {}
            self.write()


def start_node(index, wait=True, before=(), **values):
    # Another server on its own ports and database, the main of the tests is the seed; wait=False gives it back while it starts
    port = PORT + 10 * (index + 1)
    files = tempfile.TemporaryDirectory()
    subprocess.run(["dropdb", *ADMIN, "--if-exists", NODE_DATABASES[index]], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", NODE_DATABASES[index]], check=True)

    environment = {**server_environment,
                   "DATABASE_URL": f"postgresql://postgres@localhost:5432/{NODE_DATABASES[index]}",
                   "ANSEKAI_PORT": str(port),
                   "ANSEKAI_TLS_CERT": "",
                   "ANSEKAI_SETUP_TOKEN": "",
                   "ANSEKAI_TCP_PORT": str(port + 3),
                   "ANSEKAI_UDP_PORT": str(port + 4),
                   "ANSEKAI_GOSSIP_PORT": str(port + 5),
                   "ANSEKAI_PEER_PORT": str(port + 6),
                   "ANSEKAI_STORAGE_PATH": files.name,
                   "ANSEKAI_CACHE_PATH": f"{files.name}/cache",
                   "ANSEKAI_UPDATE_PATH": f"{files.name}/update",
                   "ANSEKAI_MEMBERS_FILE": f"{files.name}/members",
                   "ANSEKAI_OFFICE_FILE": f"{files.name}/office.json",
                   "ANSEKAI_ROOT_PATH": f"{files.name}/etc",
                   "ANSEKAI_UPDATE_EMPTY": "2",
                   **values}
    # E2E_NODE_BINARY is another build for the nodes: servers of two versions run side by side for days while a release goes out
    process = subprocess.Popen([*before, os.environ.get("E2E_NODE_BINARY") or sys.argv[1]], env=environment)
    process.files = files
    process.environment = environment
    nodes.append(process)

    if wait:
        wait_for_node(port)

    return process, f"http://127.0.0.1:{port}"


def start_node_on(database, index):
    """A server on a database that is there already, start_node() makes an empty one."""
    port = PORT + 10 * (index + 1)
    files = tempfile.TemporaryDirectory()
    environment = {**server_environment, "DATABASE_URL": f"postgresql://postgres@localhost:5432/{database}", "ANSEKAI_PORT": str(port), "ANSEKAI_TLS_CERT": "",
                   "ANSEKAI_TCP_PORT": str(port + 3), "ANSEKAI_UDP_PORT": str(port + 4), "ANSEKAI_GOSSIP_PORT": str(port + 5), "ANSEKAI_PEER_PORT": str(port + 6),
                   "ANSEKAI_STORAGE_PATH": files.name, "ANSEKAI_CACHE_PATH": f"{files.name}/cache", "ANSEKAI_UPDATE_PATH": f"{files.name}/update",
                   "ANSEKAI_MEMBERS_FILE": f"{files.name}/members", "ANSEKAI_OFFICE_FILE": f"{files.name}/office.json", "ANSEKAI_ROOT_PATH": f"{files.name}/etc"}
    process = subprocess.Popen([sys.argv[1]], env=environment)
    process.files = files
    process.environment = environment
    nodes.append(process)
    wait_for_node(port)

    return process, f"http://127.0.0.1:{port}"


def join_code(admin, path, name=""):
    """A code for one new server from the network page of the main, it is good once."""
    status, _, text = call("POST", "/api/admin/network/invite", {"name": name}, cookie=admin, extra={"X-Ansekai-Admin": path})
    check(status == 201, f"a code for a new server, got {status} {text}")
    return json.loads(text)["code"]


def forget_member(admin, path, name):
    """A test node starts empty under the name of a node of the tests before: the name of a member is its own, so the admin forgets the old member first,
    the games it held go before, a fresh node would hold them empty. Gives a code for the new one."""
    main_sql(f"UPDATE games SET deleted_at = now(), home_stopped = true WHERE home = '{name}' AND deleted_at IS NULL")
    call("POST", "/api/admin/network/remove", {"name": name, "forget": True}, cookie=admin, extra={"X-Ansekai-Admin": path})
    return join_code(admin, path, name)


def wait_for_node(port):
    # A port that takes connections isn't enough, the server must answer. A machine with other work needs longer for the migrations of an empty database
    for _ in range(400):
        try:
            if call("GET", "/api/site", base=f"http://127.0.0.1:{port}")[0] == 200:
                return
        except OSError:
            pass

        time.sleep(0.05)

    check(False, "the node starts")


def stop_node(process):
    process.terminate()
    process.wait()


def sql(database, text):
    # What psql said goes along, a failed query is otherwise only its exit status
    done = subprocess.run(["psql", *ADMIN, "-d", database, "-tAc", text], capture_output=True, text=True)

    if done.returncode != 0:
        raise RuntimeError(f"psql on {database} failed with {done.returncode}: {done.stderr.strip()}")

    return unlocked(done.stdout.strip())


def unlocked(value):
    # The secrets of site_settings are locked in the database, a test that plays a member or forges a ticket opens them with the key file of the servers
    if not value.startswith("enc1:"):
        return value

    with open(SECRET_KEY) as file:
        key = bytes.fromhex(file.read().strip())

    raw = bytes.fromhex(value[5:])

    return AESGCM(key).decrypt(raw[:12], raw[12:], None).decode()


def node_sql(text):
    return sql(NODE_DATABASES[0], text)


def main_sql(text):
    return sql(DATABASE, text)


def cql(statement):
    # A run without a ScyllaDB leaves the one of a developer alone
    check(WITH_SCYLLA, "this test needs a ScyllaDB, the run has none")

    user, _, password = os.environ.get("E2E_SCYLLA_LOGIN", "").partition(":")
    command = ["docker", "exec", SCYLLA_CONTAINER, "cqlsh", *(["-u", user, "-p", password] if user else []), "-e", statement]
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def scylla_rows(statement):
    # cqlsh prints a table, the rows are the lines between the dashes and the count
    lines = cql(statement).splitlines()
    start = next(index for index, line in enumerate(lines) if line.startswith("-"))
    return [[part.strip() for part in line.split("|")] for line in lines[start + 1:] if line.strip() and not line.startswith("(")]


def start_node_again(process, index):
    # The same database and folder, only the process is new
    port = PORT + 10 * (index + 1)
    restarted = subprocess.Popen(process.args, env=process.environment)
    restarted.files = process.files
    restarted.environment = process.environment
    nodes.append(restarted)
    wait_for_node(port)

    return restarted, f"http://127.0.0.1:{port}"
