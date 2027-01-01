#!/usr/bin/env python3
# Runs a program with a terminal and types what it asks for, like somebody at the keyboard: a password goes to no other place than a terminal
#   answers.py '[["what it asks", "the answer"], ...]' <program> [arguments]      each answer once and in this order, ^C presses Ctrl+C
import json, os, pty, select, sys

asked, seen, ended = json.loads(sys.argv[1]), b"", False
child, terminal = pty.fork()

if child == 0:
    os.execvp(sys.argv[2], sys.argv[2:])

while not ended:
    ready, _, _ = select.select([terminal], [], [], 600)

    try:
        piece = os.read(terminal, 65536) if ready else b""
    except OSError:
        piece = b""

    ended = not piece
    seen += piece
    os.write(1, piece)

    if asked and asked[0][0].encode() in seen:
        seen = b""
        answer = asked.pop(0)[1]
        os.write(terminal, b"\x03" if answer == "^C" else answer.encode() + b"\n")

sys.exit(os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]))
