// A reader of the part of Luau that Kumi can draw, it turns code into a tree and says on which line something can't be read

export class LuauError extends Error {
  readonly line: number;

  constructor(line: number, message: string) {
    super(`Line ${line}: ${message}`);
    this.line = line;
  }
}

export type Expr =
  | { k: "nil" }
  | { k: "bool"; v: boolean }
  | { k: "num"; v: number }
  | { k: "str"; v: string }
  | { k: "name"; name: string }
  | { k: "index"; obj: Expr; key: Expr }
  | { k: "call"; fn: Expr; args: Expr[] }
  | { k: "method"; obj: Expr; name: string; args: Expr[] }
  | { k: "table"; fields: { key: string | null; value: Expr }[] }
  | { k: "bin"; op: string; a: Expr; b: Expr }
  | { k: "un"; op: string; a: Expr }
  | { k: "ifexp"; cond: Expr; yes: Expr; no: Expr }
  | { k: "func"; params: string[]; body: Stmt[]; line: number };

export type Stmt =
  | { k: "local"; names: string[]; values: Expr[]; line: number }
  | { k: "assign"; targets: Expr[]; values: Expr[]; line: number }
  | { k: "call"; e: Expr; line: number }
  | { k: "if"; cond: Expr; yes: Stmt[]; no: Stmt[] | null; line: number }
  | { k: "fornum"; name: string; first: Expr; last: Expr; step: Expr | null; body: Stmt[]; line: number }
  | { k: "forin"; names: string[]; exprs: Expr[]; body: Stmt[]; line: number }
  | { k: "return"; values: Expr[]; line: number }
  | { k: "do"; body: Stmt[]; line: number };

type Token = { t: "name" | "num" | "str" | "op" | "eof"; v: string; line: number; num?: number };

const keywords = new Set(["and", "break", "continue", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"]);
const symbols = ["...", "..", "==", "~=", "<=", ">=", "//", "+=", "-=", "*=", "/=", "::", "->", "+", "-", "*", "/", "%", "^", "#", "<", ">", "=", "(", ")", "{", "}", "[", "]", ";", ":", ",", ".", "?", "|", "&"];

function tokens(source: string): Token[] {
  const out: Token[] = [];
  let at = 0;
  let line = 1;

  const longBracket = (start: number) => {
    const match = /^\[(=*)\[/.exec(source.slice(start));

    if (!match) {
      return null;
    }

    const close = `]${match[1]}]`;
    const end = source.indexOf(close, start + match[0].length);

    if (end < 0) {
      throw new LuauError(line, "a long string or comment never ends");
    }

    const text = source.slice(start + match[0].length, end);

    return { text, next: end + close.length };
  };

  while (at < source.length) {
    const char = source[at]!;

    if (char === "\n") {
      line++;
      at++;
      continue;
    }

    if (/\s/.test(char)) {
      at++;
      continue;
    }

    if (source.startsWith("--", at)) {
      const long = longBracket(at + 2);

      if (long) {
        line += long.text.split("\n").length - 1;
        at = long.next;
      } else {
        while (at < source.length && source[at] !== "\n") {
          at++;
        }
      }

      continue;
    }

    if (/[A-Za-z_]/.test(char)) {
      const match = /^[A-Za-z_]\w*/.exec(source.slice(at))![0];

      out.push({ t: "name", v: match, line });
      at += match.length;
      continue;
    }

    if (/\d/.test(char) || (char === "." && /\d/.test(source[at + 1] ?? ""))) {
      const match = /^(0[xX][0-9a-fA-F_]+|0[bB][01_]+|(\d[\d_]*)?\.?[\d_]*([eE][+-]?\d+)?)/.exec(source.slice(at))![0];
      const clean = match.replace(/_/g, "");
      const value = /^0[bB]/.test(clean) ? parseInt(clean.slice(2), 2) : Number(clean);

      out.push({ t: "num", v: match, line, num: value });
      at += match.length;
      continue;
    }

    if (char === '"' || char === "'") {
      let text = "";
      let index = at + 1;

      while (index < source.length && source[index] !== char) {
        if (source[index] === "\n") {
          throw new LuauError(line, "a string never ends");
        }

        if (source[index] === "\\") {
          const next = source[index + 1] ?? "";
          const escapes: Record<string, string> = { n: "\n", t: "\t", r: "\r", "\\": "\\", '"': '"', "'": "'", a: "\x07", b: "\b", f: "\f", v: "\v", "0": "\0" };

          if (/\d/.test(next)) {
            const digits = /^\d{1,3}/.exec(source.slice(index + 1))![0];

            text += String.fromCharCode(Number(digits));
            index += 1 + digits.length;
            continue;
          }

          text += escapes[next] ?? next;
          index += 2;
          continue;
        }

        text += source[index];
        index++;
      }

      out.push({ t: "str", v: text, line });
      at = index + 1;
      continue;
    }

    if (char === "[") {
      const long = longBracket(at);

      if (long) {
        out.push({ t: "str", v: long.text.replace(/^\n/, ""), line });
        line += long.text.split("\n").length - 1;
        at = long.next;
        continue;
      }
    }

    if (char === "`") {
      throw new LuauError(line, "Kumi can't draw text with ` yet, use \" and Join");
    }

    const symbol = symbols.find((item) => source.startsWith(item, at));

    if (!symbol) {
      throw new LuauError(line, `Kumi can't read ${char}`);
    }

    out.push({ t: "op", v: symbol, line });
    at += symbol.length;
  }

  out.push({ t: "eof", v: "", line });

  return out;
}

// Binary operators from the loosest to the tightest, .. and ^ group to the right
const levels: { ops: string[]; right?: boolean }[] = [
  { ops: ["or"] },
  { ops: ["and"] },
  { ops: ["<", ">", "<=", ">=", "~=", "=="] },
  { ops: [".."], right: true },
  { ops: ["+", "-"] },
  { ops: ["*", "/", "//", "%"] },
];

export function parse(source: string): Stmt[] {
  const stream = tokens(source);
  let at = 0;

  const peek = (offset = 0) => stream[Math.min(at + offset, stream.length - 1)]!;
  const next = () => stream[at++]!;
  const is = (value: string, offset = 0) => {
    const token = peek(offset);

    return (token.t === "op" || token.t === "name") && token.v === value;
  };
  const accept = (value: string) => (is(value) ? (next(), true) : false);
  const expect = (value: string) => {
    if (!accept(value)) {
      throw new LuauError(peek().line, `expected ${value} here, found ${peek().v || "the end"}`);
    }
  };
  const name = (typed = false) => {
    const token = next();

    if (token.t !== "name" || keywords.has(token.v)) {
      throw new LuauError(token.line, `expected a name, found ${token.v || "the end"}`);
    }

    // A type after a new name is Luau that Kumi skips
    if (typed && is(":") && peek(1).t === "name") {
      next();
      next();
    }

    return token.v;
  };

  const block = (until: string[]): Stmt[] => {
    const body: Stmt[] = [];

    while (!until.some((word) => is(word)) && peek().t !== "eof") {
      body.push(statement());
      accept(";");
    }

    return body;
  };

  const functionBody = (line: number): Expr => {
    expect("(");

    const params: string[] = [];

    while (!is(")")) {
      if (accept("...")) {
        throw new LuauError(line, "Kumi can't draw a function of any number of values");
      }

      params.push(name(true));

      if (!accept(",")) {
        break;
      }
    }

    expect(")");

    const body = block(["end"]);

    expect("end");

    return { k: "func", params, body, line };
  };

  const table = (): Expr => {
    const fields: { key: string | null; value: Expr }[] = [];

    expect("{");

    while (!is("}")) {
      if (is("[")) {
        throw new LuauError(peek().line, "Kumi draws tables with plain names as keys, like { score = 1 }");
      }

      if (peek().t === "name" && !keywords.has(peek().v) && is("=", 1)) {
        const key = next().v;

        next();
        fields.push({ key, value: expression() });
      } else {
        fields.push({ key: null, value: expression() });
      }

      if (!accept(",") && !accept(";")) {
        break;
      }
    }

    expect("}");

    return { k: "table", fields };
  };

  const args = (): Expr[] => {
    if (peek().t === "str") {
      return [{ k: "str", v: next().v }];
    }

    if (is("{")) {
      return [table()];
    }

    expect("(");

    const values: Expr[] = [];

    while (!is(")")) {
      values.push(expression());

      if (!accept(",")) {
        break;
      }
    }

    expect(")");

    return values;
  };

  const primary = (): Expr => {
    const token = peek();
    let expr: Expr;

    if (accept("(")) {
      expr = expression();
      expect(")");
    } else if (token.t === "name" && !keywords.has(token.v)) {
      expr = { k: "name", name: next().v };
    } else {
      throw new LuauError(token.line, `Kumi can't read ${token.v || "the end"} here`);
    }

    for (;;) {
      if (accept(".")) {
        expr = { k: "index", obj: expr, key: { k: "str", v: name() } };
      } else if (is("[") && !(peek(1).t === "op" && peek(1).v === "[")) {
        next();
        expr = { k: "index", obj: expr, key: expression() };
        expect("]");
      } else if (accept(":")) {
        const method = next().v;

        expr = { k: "method", obj: expr, name: method, args: args() };
      } else if (is("(") || is("{") || peek().t === "str") {
        expr = { k: "call", fn: expr, args: args() };
      } else {
        return expr;
      }
    }
  };

  const simple = (): Expr => {
    const token = peek();

    if (token.t === "num") {
      next();
      return { k: "num", v: token.num ?? 0 };
    }

    if (token.t === "str") {
      next();
      return { k: "str", v: token.v };
    }

    if (accept("nil")) {
      return { k: "nil" };
    }

    if (accept("true")) {
      return { k: "bool", v: true };
    }

    if (accept("false")) {
      return { k: "bool", v: false };
    }

    if (is("{")) {
      return table();
    }

    if (accept("function")) {
      return functionBody(token.line);
    }

    if (accept("if")) {
      const cond = expression();

      expect("then");

      const yes = expression();

      if (is("elseif")) {
        throw new LuauError(token.line, "Kumi draws if expressions with one else");
      }

      expect("else");

      return { k: "ifexp", cond, yes, no: expression() };
    }

    if (accept("...")) {
      throw new LuauError(token.line, "Kumi can't draw ...");
    }

    return primary();
  };

  // Unary operators sit under ^, so -2 ^ 2 is -(2 ^ 2)
  const unary = (): Expr => {
    if (accept("not")) {
      return { k: "un", op: "not", a: unary() };
    }

    if (accept("#")) {
      return { k: "un", op: "#", a: unary() };
    }

    if (accept("-")) {
      const value = unary();

      return value.k === "num" ? { k: "num", v: -value.v } : { k: "un", op: "-", a: value };
    }

    const base = simple();

    if (accept("^")) {
      return { k: "bin", op: "^", a: base, b: unary() };
    }

    return base;
  };

  const level = (index: number): Expr => {
    if (index === levels.length) {
      return unary();
    }

    const { ops, right } = levels[index]!;
    let left = level(index + 1);

    while (ops.some((op) => is(op))) {
      const op = next().v;
      const rest = right ? level(index) : level(index + 1);

      left = { k: "bin", op, a: left, b: rest };

      if (right) {
        break;
      }
    }

    return left;
  };

  const expression = (): Expr => {
    const value = level(0);

    // A cast of Luau types changes nothing that runs
    if (accept("::")) {
      next();
    }

    return value;
  };

  const list = (): Expr[] => {
    const values = [expression()];

    while (accept(",")) {
      values.push(expression());
    }

    return values;
  };

  // An elseif is an if inside the else, the one end at the bottom closes them all
  const ifRest = (line: number): Stmt => {
    const cond = expression();

    expect("then");

    const yes = block(["elseif", "else", "end"]);

    if (is("elseif")) {
      const inner = next().line;

      return { k: "if", cond, yes, no: [ifRest(inner)], line };
    }

    const no = accept("else") ? block(["end"]) : null;

    expect("end");

    return { k: "if", cond, yes, no, line };
  };

  const statement = (): Stmt => {
    const token = peek();
    const line = token.line;

    for (const word of ["while", "repeat", "goto", "break", "continue"]) {
      if (is(word)) {
        throw new LuauError(line, `Kumi can't draw ${word} yet, use For range or For each`);
      }
    }

    if (is("type") && peek(1).t === "name" && is("=", 2)) {
      throw new LuauError(line, "Kumi can't draw types");
    }

    if (accept("local")) {
      if (is("function")) {
        throw new LuauError(line, "Kumi can't draw functions of your own yet");
      }

      const names = [name(true)];

      while (accept(",")) {
        names.push(name(true));
      }

      return { k: "local", names, values: accept("=") ? list() : [], line };
    }

    if (is("function")) {
      throw new LuauError(line, "Kumi can't draw functions of your own yet");
    }

    if (accept("if")) {
      return ifRest(line);
    }

    if (accept("for")) {
      const first = name(true);

      if (accept("=")) {
        const start = expression();

        expect(",");

        const last = expression();
        const step = accept(",") ? expression() : null;

        expect("do");

        const body = block(["end"]);

        expect("end");

        return { k: "fornum", name: first, first: start, last, step, body, line };
      }

      const names = [first];

      while (accept(",")) {
        names.push(name(true));
      }

      expect("in");

      const exprs = list();

      expect("do");

      const body = block(["end"]);

      expect("end");

      return { k: "forin", names, exprs, body, line };
    }

    if (accept("return")) {
      const values = is("end") || is(";") || peek().t === "eof" || is("else") || is("elseif") ? [] : list();

      return { k: "return", values, line };
    }

    if (accept("do")) {
      const body = block(["end"]);

      expect("end");

      return { k: "do", body, line };
    }

    const first = primary();

    if (is("=") || is(",")) {
      const targets = [first];

      while (accept(",")) {
        targets.push(primary());
      }

      expect("=");

      return { k: "assign", targets, values: list(), line };
    }

    for (const op of ["+=", "-=", "*=", "/="]) {
      if (accept(op)) {
        return { k: "assign", targets: [first], values: [{ k: "bin", op: op[0]!, a: first, b: expression() }], line };
      }
    }

    if (first.k !== "call" && first.k !== "method") {
      throw new LuauError(line, "this line does nothing Kumi can draw");
    }

    return { k: "call", e: first, line };
  };

  const body = block([]);

  if (peek().t !== "eof") {
    throw new LuauError(peek().line, `Kumi can't read ${peek().v} here`);
  }

  return body;
}
