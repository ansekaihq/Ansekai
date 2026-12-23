#!/usr/bin/env node
import { createInterface } from "node:readline/promises";

import { main } from "../src/cli.mjs";

// Only a person at a terminal can say yes, a script gets no question
async function confirm(question) {
  if (!process.stdin.isTTY || !process.stderr.isTTY) {
    return false;
  }

  const terminal = createInterface({ input: process.stdin, output: process.stderr });

  try {
    return /^y(es)?$/i.test((await terminal.question(`${question} [y/N] `)).trim());
  } finally {
    terminal.close();
  }
}

process.exitCode = await main(process.argv.slice(2), { env: process.env, cwd: process.cwd(), out: process.stdout, err: process.stderr, confirm });
