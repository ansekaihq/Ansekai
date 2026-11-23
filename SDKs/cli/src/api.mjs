// The calls of the panel the CLI makes with a deploy key, every answer is JSON

export class ApiError extends Error {
  constructor(status, code, body) {
    super(code);
    this.status = status;
    this.code = code;
    this.body = body;
  }
}

export class Api {
  constructor(url, key, fetchImpl = globalThis.fetch) {
    this.url = url.replace(/\/+$/, "");
    this.key = key;
    this.fetch = fetchImpl;
  }

  async call(method, path, body) {
    let response;

    try {
      response = await this.fetch(`${this.url}${path}`, {
        method,
        headers: { Authorization: `Bearer ${this.key}`, ...(body ? { "Content-Type": "application/json" } : {}) },
        body: body ? JSON.stringify(body) : undefined,
      });
    } catch (error) {
      throw new ApiError(0, "unreachable", { message: error.cause?.message ?? error.message });
    }

    const text = await response.text();
    let answer = {};

    try {
      answer = text ? JSON.parse(text) : {};
    } catch {
      throw new ApiError(response.status, "not_json", { text: text.slice(0, 200) });
    }

    if (!response.ok) {
      throw new ApiError(response.status, answer.error ?? `status_${response.status}`, answer);
    }

    return answer;
  }

  get(path) {
    return this.call("GET", path);
  }

  post(path, body) {
    return this.call("POST", path, body);
  }
}
