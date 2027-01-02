"""What a server needs to come back on another machine: the files of players in its locked copies, and one machine that stops when there are two of it."""
import base64
import contextlib
import functools
import grp
import gzip
import hashlib
import http.client
import http.server
import importlib.machinery
import importlib.util
import io
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import types
import urllib.parse

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from harness import *  # noqa: F401,F403
from members import wait_for


def copies_program(files):
    """ansekai-copies with its folders in a folder of the test and small packs. In the test of the deploy it talks to a stand-in, here to the real server."""
    loader = importlib.machinery.SourceFileLoader("ansekai_copies", os.path.join(os.path.dirname(__file__), "../../../deploy/scripts/copies.py"))
    copies = importlib.util.module_from_spec(importlib.util.spec_from_loader("ansekai_copies", loader))
    sys.dont_write_bytecode = True
    loader.exec_module(copies)
    copies.ETC, copies.OUT, copies.KEPT, copies.STATE = (f"{files}/{name}" for name in ("etc", "out", "kept", "state"))
    copies.INDEX, copies.WROTE, copies.TOKEN = f"{files}/files.index.gz", f"{files}/files.accounts.json", server_environment["ANSEKAI_COPY_TOKEN"]
    copies.PACK, copies.STEP, copies.SPARE, copies.SPARE_HERE = 1 << 20, 64 << 10, 0, 0

    for folder in (copies.ETC, copies.OUT, copies.STATE):
        os.makedirs(folder)

    open(f"{copies.ETC}/ansekai.env", "w").write(f"ANSEKAI_PORT={PORT}\n")
    copies.real_setting = copies.setting
    # At GitHub the tests run as root on a machine without the user of an installed server: its group is the one of whoever runs them
    copies.grp = types.SimpleNamespace(getgrnam=lambda name: grp.getgrgid(os.getgid()))

    return copies


def objects(port=PORT, token=None, path="/objects?bucket=files", headers=None):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    connection.request("GET", path, headers={**({"Authorization": f"Bearer {token}"} if token else {}), **(headers or {})})
    response = connection.getresponse()
    data = response.read()
    connection.close()

    return response.status, data


def only_objects(folder, port, **values):
    """The server program that gives nothing but the files of a store."""
    process = subprocess.Popen([sys.argv[1], "--objects"], env={**server_environment, "ANSEKAI_STORAGE_PATH": folder, "ANSEKAI_PORT": str(port), **values}, stdout=subprocess.DEVNULL)
    wait_for_server(port)

    return process


def store_of(folder, port, token_file):
    """Everything in a store as (bucket, key): (size, type, bytes), as root would read it."""
    token, files = "a" * 64, {}
    open(token_file, "w").write(token)
    process = only_objects(folder, port, ANSEKAI_COPY_TOKEN=token_file)

    for bucket in ("files", "site"):
        for one in json.loads(objects(port, token, f"/objects?bucket={bucket}")[1])["objects"]:
            files[bucket, one["key"]] = (one["size"], one["type"], objects(port, token, "/objects/bytes?" + urllib.parse.urlencode({"bucket": bucket, "key": one["key"]}))[1])

    process.terminate()
    process.wait()
    os.remove(token_file)

    return files


def unpacked(copies, index):
    """What ansekai-copies unpack writes for ansekai --put-objects."""
    with tempfile.TemporaryFile() as out:
        kept, sys.stdout = sys.stdout, io.TextIOWrapper(out, write_through=True)

        try:
            with contextlib.redirect_stderr(io.StringIO()):
                copies.unpack(index, f"{copies.OUT}/packs")
        finally:
            sys.stdout.detach()
            sys.stdout = kept

        out.seek(0)
        return out.read()


def keeps_the_packs(copies, files, number):
    """Another server takes a copy with its packs from the real server, and nothing else than what was signed."""
    out, key = server_environment["ANSEKAI_COPIES_PATH"], Ed25519PrivateKey.generate()
    public = base64.b64encode(key.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)).decode()
    shutil.rmtree(out, ignore_errors=True)
    shutil.copytree(copies.OUT, out)
    open(f"{copies.ETC}/ansekai.env", "w").write(f"DATABASE_URL=postgresql://postgres:x@127.0.0.1:5432/{DATABASE}\nANSEKAI_INSECURE_NETWORK=true\n")
    open(f"{copies.ETC}/backup.pub", "w").write("age1pq1" + "q" * 200 + "\n")
    open(f"{copies.ETC}/copy-takes", "w").write(f"{BASE} {public}\n")
    open(f"{copies.ETC}/secret.key", "w").write(open(server_environment["ANSEKAI_SECRET_KEY_FILE"]).read())
    copies.setting, usual = copies.real_setting, copies.setting
    # An address of its own: the test before this one asked for as many copies as one address gets in an hour
    http.client.HTTPConnection, plain = functools.partial(http.client.HTTPConnection, source_address=("127.0.0.5", 0)), http.client.HTTPConnection
    kept = f"{copies.KEPT}/{urllib.parse.quote(BASE.split('://')[1], safe='.-')}"

    def leaves(number, listed, **more):
        data = os.urandom(5000)
        packs = copies.packs_in(listed)
        text = open(listed, "rb").read()
        label = json.dumps({"server": BASE, "number": number, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(), "keys": copies.hash_of_keys(),
                            "files": hashlib.sha256(text).hexdigest(), "list": len(text), "packs": len(packs or {}), "packed": sum((packs or {}).values()), **more}).encode()
        for ending, content in ((".age", data), (".files", text), (".json.sig", key.sign(label)), (".json", label)):
            open(f"{out}/{number}{ending}", "wb").write(content)

    def takes():
        with contextlib.redirect_stdout(io.StringIO()) as said:
            copies.take_all()
        problem = json.load(open(f"{copies.STATE}/copies.json"))["servers"][0]["problem"]
        return problem, said.getvalue()

    now = int(time.time()) - 50
    wanted = copies.packs_in(f"{copies.OUT}/{number}.files")
    leaves(now, f"{copies.OUT}/{number}.files")
    # The first pack is changed on its way: nothing gets a name that isn't what was signed, and the copy itself is here all the same
    first = next(iter(wanted))
    data = open(f"{out}/packs/{first}", "rb").read()
    open(f"{out}/packs/{first}", "wb").write(data[:-1] + bytes([data[-1] ^ 1]))
    problem, said = takes()
    check("a pack of copy" in problem and "isn't the one it signed" in problem and os.path.exists(f"{kept}/{now}.age") and copies.lacks(kept, now, json.load(open(f"{kept}/{now}.json"))) > 0,
          f"a pack somebody changed isn't kept, got {problem!r} {said}")
    check(not any(name.startswith(".part") for name in os.listdir(f"{kept}/packs")), "and leaves nothing")
    # A pack that isn't there is no reason to ring before a day is over, and the server doesn't count as one whose copy came
    os.remove(f"{out}/packs/{first}")
    problem, said = takes()
    check(problem == "" and "it answers 404 for a pack" in said and "whole" not in json.load(open(f"{kept}/state")), f"a pack that is missing for an hour is no alarm yet, got {problem!r} {said}")
    state = json.load(open(f"{kept}/state"))
    json.dump({**state, "since": now - 2 * 86400}, open(f"{kept}/state", "w"))
    check("packs with files of players of the newest one didn't come for more than a day" in takes()[0], "after a day it is")
    open(f"{out}/packs/{first}", "wb").write(data)
    problem, _ = takes()
    check(problem == "" and copies.here(kept) == wanted and json.load(open(f"{kept}/state"))["whole"] == now, f"with all of them the copy is whole, got {problem!r}")
    check(copies.lacks(kept, now, json.load(open(f"{kept}/{now}.json"))) == 0, "and says that it lacks nothing")

    # More than there is room for: the ones that are here stay, and of the new ones those come that fit. All or none would leave everybody without the files of today
    room = sum(wanted.values()) // (1 << 20) + 2
    copies.setting = lambda name: str(room) if name == "ANSEKAI_COPY_FILES_MB" else copies.real_setting(name)
    more = {hashlib.sha256(data).hexdigest(): data for data in (os.urandom(copies.PACK) for _ in range(4))}
    for name, data in more.items():
        open(f"{out}/packs/{name}", "wb").write(data)
    open(f"{files}/more.files", "w").write(open(f"{copies.OUT}/{number}.files").read() + "".join(f"{name} {len(data)}\n" for name, data in more.items()))
    leaves(now + 1, f"{files}/more.files")
    problem, _ = takes()
    there = copies.here(kept)
    check("ANSEKAI_COPY_FILES_MB in ansekai.env of this server gives them more" in problem and wanted.items() <= there.items() and 1 <= len(there) - len(wanted) < 4 and sum(there.values()) <= room << 20
          and f"{len(wanted) + 4 - len(there)} packs" in problem and os.path.exists(f"{kept}/{now + 1}.age"), f"a server full of files pushes nothing out, and a part of them comes, got {problem!r}")
    # A list as long as it is allowed to be, of every copy that is kept, would take all of the memory of this server: no longer than there is room for what it names
    copies.setting = lambda name: "1" if name == "ANSEKAI_COPY_FILES_MB" else copies.real_setting(name)
    open(f"{files}/long.files", "w").write("".join(f"{index:064x} {copies.STEP}\n" for index in range(200)))
    leaves(now + 2, f"{files}/long.files")
    check("names more packs with files of players than there is room for" in takes()[0] and not os.path.exists(f"{kept}/{now + 2}.age"), "a list that names more than there could be room for isn't taken")
    for ending in (".age", ".files", ".json.sig", ".json"):
        os.remove(f"{out}/{now + 2}{ending}")
    copies.setting = copies.real_setting

    # Lists that aren't any: a name that leaves the folder, a size that is none, one without an end. Nothing of them comes, the copies of before stay
    for index, text in enumerate(("../../../etc/passwd 5\n", f"{'0' * 64} -1\n", f"{'0' * 64} {copies.PACK + 1}\n", "x\n" * 100)):
        open(f"{files}/bad.files", "w").write(text)
        leaves(now + 2 + index, f"{files}/bad.files")
        problem, _ = takes()
        check("the list of files of copy" in problem and not os.path.exists(f"{kept}/{now + 2 + index}.age"), f"a list with {text[:30]!r} isn't taken, got {problem!r}")
        for ending in (".age", ".files", ".json.sig", ".json"):
            os.remove(f"{out}/{now + 2 + index}{ending}")
    leaves(now + 9, f"{files}/bad.files", list=1 << 40)
    check("what it says about a copy can't be read" in takes()[0], "nor one that is as long as the disk")
    # One that suddenly has no files at all
    leaves(now + 10, f"{files}/more.files")
    label = {name: value for name, value in json.load(open(f"{out}/{now + 10}.json")).items() if name not in ("files", "list", "packs", "packed")}
    text = json.dumps(label).encode()
    open(f"{out}/{now + 10}.json", "wb").write(text)
    open(f"{out}/{now + 10}.json.sig", "wb").write(key.sign(text))
    os.remove(f"{out}/{now + 9}.json")
    check("has no files of players, the one before had them" in takes()[0], "a copy that lost its files is told")
    # Packs leave with the last copy that names them
    for number in list(copies.copies_in(kept)):
        if number != now:
            copies.forget(kept, number)
    copies.tidy(kept, 1 << 40, now)
    check(copies.here(kept) == wanted, "the packs of a copy that stays stay")
    copies.forget(kept, now)
    copies.tidy(kept, 1 << 40, now)
    check(copies.here(kept) == {}, "and go with it")

    shutil.rmtree(out)
    copies.setting, http.client.HTTPConnection = usual, plain


def test_files_in_copies(admin, path):
    def player_of(email, name):
        # A game of an account, and how a player of it asks
        owner = new_account(email)
        game_id = json.loads(create_game(owner, name)[2])["game"]["id"]
        key = {"X-Ansekai-Key": game_detail(owner, game_id)["apiKey"], **PANEL}
        check(call("POST", "/api/game/auth-method", {"gameId": game_id, "method": "email_password", "enabled": True}, cookie=owner)[0] == 200, "players sign in with a password")
        session = json.loads(call("POST", "/api/players/register", {"email": "copied@example.com", "password": "a good password"}, extra=key)[2])

        return game_id, {**key, "Authorization": f"Bearer {session['token']}"}

    game_id, key = player_of("copied.files@example.com", "Copied Files")

    def upload(data, name="file.bin", content_type="application/octet-stream", player=key):
        connection = http.client.HTTPConnection("127.0.0.1", PORT, timeout=20)
        connection.request("POST", "/api/storage/upload?" + urllib.parse.urlencode({"name": name}), body=data, headers={**player, "Content-Type": content_type})
        response = connection.getresponse()
        body = json.loads(response.read())
        connection.close()
        check(response.status == 201, f"upload {name}, got {response.status} {body}")

        return body["file"]["id"]

    # Small ones, one without a byte, and one that needs more than two packs
    contents = {name: data for name, data in (("a.txt", b"the words of a player"), ("empty.bin", b""), ("big.bin", os.urandom(2_400_000)),
                                              *((f"{index}.bin", os.urandom(90_000 + index)) for index in range(8)))}
    ids = {name: upload(data, name, "text/plain" if name.endswith(".txt") else "application/octet-stream") for name, data in contents.items()}
    object_of = {name: main_sql(f"SELECT object FROM storage_files WHERE id = '{file}'") for name, file in ids.items()}

    # Nobody but root of this machine: without its token the routes aren't there, neither with half of it nor on the ports of game clients
    token_file = server_environment["ANSEKAI_COPY_TOKEN"]
    everything = "/objects/bytes?" + urllib.parse.urlencode({"bucket": "files", "key": object_of["a.txt"]})

    for asked in ("/objects?bucket=files", everything):
        check(objects(path=asked)[0] == 404 and objects(token="", path=asked)[0] == 404 and objects(token="a" * 64, path=asked)[0] == 404, "without the file of root there is no such route")
        check(objects(path=asked, headers={"X-Ansekai-Frontend": FRONTEND_SECRET, "X-Ansekai-Client": "127.0.0.1", "Cookie": f"ansekai_session={admin}"})[0] == 404, "not for the admin either")

    open(token_file, "w").write("ab" * 32)
    check(objects(token="ab" * 32)[0] == 200 and objects(token="ab" * 32, path=everything) == (200, contents["a.txt"]), "root reads the files with it")
    check(objects(token="ab" * 31 + "ac")[0] == 404 and objects(token="ab" * 31)[0] == 404 and objects()[0] == 404, "and with no other token")
    secure = http.client.HTTPSConnection("127.0.0.1", TLS_PORT, timeout=20, context=ssl._create_unverified_context())
    secure.request("GET", everything, headers={"Authorization": f"Bearer {'ab' * 32}"})
    check(secure.getresponse().status == 404, "the port that is open to the internet doesn't have them, whoever knows the token")
    secure.close()
    check(objects(token="ab" * 32, path="/objects?bucket=cache")[0] == 404 and objects(token="ab" * 32, path="/objects/bytes?bucket=files&key=../../etc/passwd")[0] == 404, "nothing else is given")
    open(token_file, "w").write("ab" * 31)
    check(objects(token="ab" * 31)[0] == 404, "a file with half a token opens nothing")
    os.remove(token_file)

    with tempfile.TemporaryDirectory() as files:
        copies = copies_program(files)
        now = int(time.time())

        def locked(number):
            # What ansekai-backup does with it: the list gets the name of its copy
            with contextlib.redirect_stdout(io.StringIO()) as said:
                copies.pack(str(number))
            os.replace(f"{copies.OUT}/.part.{number}.files", f"{copies.OUT}/{number}.files")
            check(not os.path.exists(token_file), "the token is gone after a run")

            return said.getvalue()

        def index():
            return {json.loads(line)[1]: json.loads(line)[2:] for line in gzip.open(copies.INDEX, "rt")}

        check(locked(now) == "", "every file goes into a pack")
        packs = copies.packs_of(copies.OUT, now)
        check(set(object_of.values()) <= set(index()) and len(index()[object_of["big.bin"]][3]) >= 3, "each file stands in the index, a big one lies in more than one pack")
        check(packs == copies.here(copies.OUT) and all(size % copies.STEP == 0 and size <= copies.PACK for size in packs.values()), f"the sizes of the packs say little, got {packs}")
        check(all(hashlib.sha256(open(f"{copies.OUT}/packs/{name}", "rb").read()).hexdigest() == name for name in packs), "each is named after its bytes")

        everything = b"".join(open(f"{copies.OUT}/packs/{name}", "rb").read() for name in packs) + open(f"{copies.OUT}/{now}.files", "rb").read()
        check(all(data[:40] not in everything for data in contents.values() if data) and not any(name.encode() in everything for name in object_of.values()), "who keeps the packs reads nothing in them")
        check(os.stat(copies.INDEX).st_mode & 0o77 == 0, "the index with the keys is for root alone")

        # A night without anything new changes nothing, so nothing travels again
        check(locked(now + 1) == "" and copies.packs_of(copies.OUT, now + 1) == packs, "the same files stay in the same packs")

        # A file that was deleted: its key is gone with the next copy. What was left in a pack that is mostly empty now lies under other keys in another one
        before = index()
        for name in ("big.bin", "1.bin", "2.bin", "3.bin"):
            check(call("POST", "/api/storage/delete", {"id": ids[name]}, extra=key)[0] == 200, f"delete {name}")
        open(token_file, "w").write("ab" * 32)
        for _ in range(100):
            there = {one["key"] for one in json.loads(objects(token="ab" * 32)[1])["objects"]}
            if not any(object_of[name] in there for name in ("big.bin", "1.bin", "2.bin", "3.bin")):
                break
            time.sleep(0.2)
        upload(os.urandom(50_000), "later.bin")
        check(locked(now + 2) == "", "the next night")
        after = index()
        check(not any(object_of[name] in after for name in ("big.bin", "1.bin", "2.bin", "3.bin")), "nobody has the key of a file that was deleted")
        secrets_before = {part[3] for rest in before.values() for part in rest[3]}
        moved = [name for name in ("a.txt", "4.bin", "5.bin") if after[object_of[name]][3] != before[object_of[name]][3]]
        check(moved and all(part[3] not in secrets_before or part in [other for rest in before.values() for other in rest[3]] for rest in after.values() for part in rest[3]), "a part that moves gets another key")
        check(set(packs) <= set(copies.here(copies.OUT)), "packs an older copy names stay")
        for number in (now, now + 1):
            os.remove(f"{copies.OUT}/{number}.files")
        check(locked(now + 3) == "" and set(copies.here(copies.OUT)) == set(copies.packs_of(copies.OUT, now + 2)) | set(copies.packs_of(copies.OUT, now + 3)), "and go with it")

        # The disk changed a pack, or lost one: its files are locked anew, a copy that can't be opened is worth nothing
        name = next(iter(copies.packs_of(copies.OUT, now + 3)))
        day = (int(name[0], 16) - now // 86400) % 16 * 86400
        with open(f"{copies.OUT}/packs/{name}", "r+b") as pack:
            pack.seek(1000)
            pack.write(b"changed by the disk")
        check(locked(now + day) == "" and copies.whole_pack(copies.OUT, name) == b"" and all(copies.whole_pack(copies.OUT, pack) for pack in copies.packs_of(copies.OUT, now + day)), "a pack the disk changed is made again")

        # The same in a pack whose files move on in this very night: they come from the server and not out of it
        used = {}
        for rest in index().values():
            for name, _, size, _ in rest[3]:
                used[name] = used.get(name, 0) + size
        name = min(used, key=used.get)
        check(used[name] < copies.PACK // 2, f"the last pack has room, got {used}")
        with open(f"{copies.OUT}/packs/{name}", "r+b") as pack:
            pack.write(b"changed by the disk")
        upload(os.urandom(60_000), "one more.bin")
        other = next(number for number in range(now + day + 86400, now + day + 3 * 86400, 86400) if number // 86400 % 16 != int(name[0], 16))
        check(locked(other) == "" and name not in copies.packs_of(copies.OUT, other) and all(copies.whole_pack(copies.OUT, pack) for pack in copies.packs_of(copies.OUT, other)),
              "nothing is taken out of a pack the disk changed")
        day = other - now

        # Without its server the copy has the files of the last time and says so
        copies.setting = lambda name, port=str(PORT + 90): port if name == "ANSEKAI_PORT" else ""
        said = locked(now + 5)
        check("the files of players in it are the ones of the last time" in said and copies.packs_of(copies.OUT, now + 5) == copies.packs_of(copies.OUT, now + day), f"a server that is away is told, got {said}")
        # No room for new ones: the old ones stay in it, and it says how many are missing
        copies.setting = lambda name: {"ANSEKAI_PORT": str(PORT), "ANSEKAI_COPY_FILES_MB": "0"}.get(name, "")
        upload(os.urandom(70_000), "too much.bin")
        said = locked(now + 6)
        check("1 files of players with 0.1 MB aren't in it, there is room for 0 MB" in said and copies.packs_of(copies.OUT, now + 6) == copies.packs_of(copies.OUT, now + 5), f"what doesn't fit is told, got {said}")
        copies.setting = lambda name: str(PORT) if name == "ANSEKAI_PORT" else ""
        check(locked(now + 7) == "", "with room again it has all of them")

        # An account that deletes everything and writes it anew each day gets what it has and a tenth of the room in the weeks its copies are kept. The others don't wait for it
        churn_game, churner = player_of("churning.files@example.com", "Churning Files")
        churn_id = main_sql(f"SELECT owner_id FROM games WHERE id = '{churn_game}'")
        copies.setting = lambda name: {"ANSEKAI_PORT": str(PORT), "ANSEKAI_COPY_FILES_MB": "30"}.get(name, "")

        def rewrites(night):
            for file in main_sql(f"SELECT COALESCE(string_agg(id::text, ' '), '') FROM storage_files WHERE game_id = '{churn_game}'").split():
                check(call("POST", "/api/storage/delete", {"id": file}, extra=churner)[0] == 200, "its file of yesterday goes")
            open(token_file, "w").write("ab" * 32)
            wait_for(lambda: not any(one["account"] == churn_id for one in json.loads(objects(token="ab" * 32)[1])["objects"]), "from the disk too", 40)
            upload(os.urandom(2_000_000), f"night {night}.bin", player=churner)
            return main_sql(f"SELECT object FROM storage_files WHERE game_id = '{churn_game}'")

        said = [(rewrites(night), locked(now + 8 + night)) for night in range(3)]
        check([problem for _, problem in said[:2]] == ["", ""], f"the first nights it gets its files in, got {said}")
        fresh = upload(os.urandom(60_000), "somebody else.bin")
        check(f"1 files of players with 1.9 MB of the account {churn_id} aren't in it" in said[2][1] and said[2][0] not in index(), f"then it waits and is named, got {said}")
        check("of the account" in locked(now + 11) and main_sql(f"SELECT object FROM storage_files WHERE id = '{fresh}'") in index(), "and everybody else gets in")
        wrote = json.load(open(copies.WROTE))
        check(set(wrote[churn_id]) == {str(now + 8), str(now + 9)}, f"what it wrote is kept for the weeks of the copies, got {wrote}")
        json.dump({churn_id: {str(int(number) - 28 * 86400): size for number, size in wrote[churn_id].items()}}, open(copies.WROTE, "w"))
        check(locked(now + 12) == "" and said[2][0] in index(), "and forgotten after them")
        copies.setting = lambda name: str(PORT) if name == "ANSEKAI_PORT" else ""

        # Another server keeps them: it asks for the packs it lacks and takes only what the signed list names
        keeps_the_packs(copies, files, now + 7)

        # On the new machine: every file with the bytes and the type it had, and a second time after a cut nothing is written twice
        with tempfile.TemporaryDirectory() as fresh:
            def put(index_file=copies.INDEX, part=None, store=f"{fresh}/store"):
                done = subprocess.run([sys.argv[1], "--put-objects"], input=unpacked(copies, index_file)[:part], env={**server_environment, "ANSEKAI_STORAGE_PATH": store}, capture_output=True, timeout=120)
                return done.returncode, done.stdout.decode(), done.stderr.decode()

            total = len(index())
            code, said, wrong = put(part=len(unpacked(copies, copies.INDEX)) // 2)
            check(code == 1 and "end in the middle" in wrong, f"a line that breaks is told, got {code} {said} {wrong}")
            code, said, wrong = put()
            check(code == 0 and json.loads(said)["written"] + json.loads(said)["there"] == total and json.loads(said)["there"] > 0, f"the next run goes on, got {code} {said} {wrong}")
            code, said, _ = put()
            check(code == 0 and json.loads(said) == {"ok": True, "written": 0, "there": total, "wrong": 0}, f"and one more changes nothing, got {said}")
            back = store_of(f"{fresh}/store", PORT + 91, f"{files}/token")
            for name in ("a.txt", "empty.bin", "4.bin", "5.bin"):
                size, kind, data = back["files", object_of[name]]
                check(data == contents[name] and size == len(data) and kind == ("text/plain" if name == "a.txt" else "application/octet-stream"), f"{name} is what it was")

        # An index somebody wrote who was in the server: a hash that doesn't fit leaves that one file out, a line that is none ends it before a byte is written
        with tempfile.TemporaryDirectory() as fresh:
            lines = gzip.open(copies.INDEX, "rt").read().splitlines()
            changed = json.loads(lines[0])
            changed[4] = "0" * 64
            gzip.open(f"{files}/other.gz", "wt").write("\n".join([json.dumps(changed), *lines[1:]]) + "\n")
            code, said, wrong = put(f"{files}/other.gz", store=f"{fresh}/other")
            check(code == 0 and json.loads(said)["wrong"] == 1 and json.loads(said)["written"] == total - 1, f"one file with another hash keeps the others not away, got {code} {said} {wrong}")

            # The same part again and again: some packs would come out as more than the disk has
            whole = next(json.loads(line) for line in lines if json.loads(line)[2] > 50_000)
            times = sum(copies.here(copies.OUT).values()) // whole[2] + 2
            gzip.open(f"{files}/other.gz", "wt").write("".join(json.dumps([whole[0], f"{whole[1]}{index}", *whole[2:]]) + "\n" for index in range(times)))
            try:
                unpacked(copies, f"{files}/other.gz")
                check(False, "an index that names one part many times was taken")
            except copies.Wrong as wrong:
                check("names more bytes of files than its packs have" in str(wrong), f"got {wrong}")

            for line in ('["etc", "../../passwd", 5, "x", "' + "0" * 64 + '", []]', '["files", "x", 5, "x", "y", []]', "{}", "[" * 5000, json.dumps(["files", "x", 1 << 40, "x", "0" * 64, [["../" + "0" * 61, 0, 5, "0" * 64]]])):
                gzip.open(f"{files}/other.gz", "wt").write(line + "\n")
                try:
                    unpacked(copies, f"{files}/other.gz")
                    check(False, f"a line that is none was taken: {line[:80]}")
                except copies.Wrong:
                    pass

            for line in (b'{"bucket": "etc", "key": "x", "type": "x", "size": 1, "sha256": "' + b"0" * 64 + b'"}\nx', b"x" * 9000 + b"\n", b"[]\n", b'{"bucket": "files"}\n'):
                done = subprocess.run([sys.argv[1], "--put-objects"], input=line, env={**server_environment, "ANSEKAI_STORAGE_PATH": f"{fresh}/third"}, capture_output=True, timeout=60)
                check(done.returncode == 1 and b"isn't what is said of a file" in done.stderr or b"longer than" in done.stderr, f"the server takes no such line, got {done.returncode} {done.stderr}")

    # Two programs on one store would write over each other: the one of the server that runs is closed to every other one
    done = subprocess.run([sys.argv[1], "--put-objects"], input=b"", env=server_environment, capture_output=True, timeout=60)
    check(done.returncode == 1 and b"is open in another program" in done.stderr, f"nobody writes beside a server that runs, got {done.returncode} {done.stderr}")


def test_two_of_one_server(admin, path):
    # A server was brought back on another machine, and the old one gets its power back: the same name, the same keys, the same database. The name leads to the
    # new one, and the old one hears from it, signed with its own key, that it isn't the server any more
    node, url = start_node(0)
    # A test before this one may have left a member of that name. This one stays behind the same way, the tests after it know both
    check(call("POST", "/api/setup", {"role": "node", "code": forget_member(admin, path, url), "name": url, "language": "en", "region": "Europe"}, base=url)[0] == 201, "a node joins")
    said = json.loads(call("GET", "/api/network/life", base=url)[2])
    check(said["name"] == url and said["life"] == 0 and len(said["signature"]) == 128, f"a server says which life of it this is, got {said}")

    stop_node(node)
    subprocess.run(["dropdb", *ADMIN, "--if-exists", NODE_DATABASES[1]], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-T", NODE_DATABASES[0], NODE_DATABASES[1]], check=True)
    later = int(time.time())

    def life(number):
        sql(NODE_DATABASES[0], f"UPDATE site_settings SET life = {number}")

    def old_one():
        # The machine of before has everything the server had, at another address
        return start_node_on(NODE_DATABASES[1], 1)

    def ends(process, how, seconds=20):
        try:
            return process.wait(seconds) == how
        except subprocess.TimeoutExpired:
            return False

    # Nobody is at the name, or somebody without the key says so: the machine of before is the only one there is, and it goes on
    old, old_url = old_one()
    time.sleep(3)
    check(old.poll() is None and call("GET", "/api/network/life", base=old_url)[0] == 200, "a server whose name doesn't answer runs")

    class Impostor(http.server.BaseHTTPRequestHandler):
        answers = []
        asked = 0

        def do_GET(self):
            Impostor.asked += 1
            body = Impostor.answers[Impostor.asked % len(Impostor.answers)]
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    signs = Ed25519PrivateKey.generate()
    network = main_sql("SELECT network_id FROM site_settings")
    text = f"ansekai-life\n{network}\n{url}\n{later}".encode()
    of_main = json.loads(call("GET", "/api/network/life")[2])
    Impostor.answers = [json.dumps(answer).encode() for answer in ({"name": url, "life": later, "signature": signs.sign(text).hex()}, {"name": url, "life": later, "signature": said["signature"]},
                                                                  {**of_main, "life": later}, {"name": url, "life": "9" * 30, "signature": said["signature"]}, [], {"life": later})]
    Impostor.answers += [b"x" * 100_000, b"", b"[" * 5000]
    impostor = http.server.ThreadingHTTPServer(("127.0.0.1", int(url.rsplit(":", 1)[1])), Impostor)
    threading.Thread(target=impostor.serve_forever, daemon=True).start()
    wait_for(lambda: Impostor.asked >= 2 * len(Impostor.answers), "it asks its name again and again", 40)
    check(old.poll() is None and call("GET", "/api/network/life", base=old_url)[0] == 200, "nobody without its key stops a server, however he got to its name")
    impostor.shutdown()
    impostor.server_close()

    # The same life twice, like the server itself behind its name: nothing happens
    node, _ = start_node_again(node, 0)
    time.sleep(3)
    check(old.poll() is None and node.poll() is None, "a server that hears itself goes on")

    # It was brought back while the old one was only cut off: that one hears it within a moment, ends like with systemd, and doesn't start again
    stop_node(node)
    life(later)
    node, _ = start_node_again(node, 0)
    check(ends(old, 0), "the machine of before stops by itself once the server lives on another one")
    old = subprocess.Popen([sys.argv[1]], env=old.environment)
    check(ends(old, 78), "and its next start ends before a port opens")
    check(node.poll() is None and json.loads(call("GET", "/api/network/life", base=url)[2])["life"] == later, "the later one runs")

    # Going back makes the machine of before the later one
    sql(NODE_DATABASES[1], f"UPDATE site_settings SET life = {later + 1}")
    old, old_url = old_one()
    time.sleep(3)
    check(old.poll() is None, "after a way back it runs again")
    stop_node(old)
    stop_node(node)

    # While root brings a machine back, or after it moved the server away, nothing starts there and its database isn't touched
    subprocess.run(["dropdb", *ADMIN, NODE_DATABASES[1]], check=True)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", NODE_DATABASES[1]], check=True)

    for name in ("restoring", "moved"):
        with tempfile.TemporaryDirectory() as etc:
            os.makedirs(f"{etc}/{name}")
            process = subprocess.Popen([sys.argv[1]], env={**old.environment, "ANSEKAI_ROOT_PATH": etc})
            check(ends(process, 78) and sql(NODE_DATABASES[1], "SELECT count(*) FROM pg_tables WHERE schemaname = 'public'") == "0", f"with {name} there no server starts")
