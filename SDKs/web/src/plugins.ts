import type { Auth } from "./auth.js";

// The Plugins module, code that runs on the server where players can't change it
export class Plugins {
  private readonly auth: Auth;

  constructor(auth: Auth) {
    this.auth = auth;
  }

  // Run a function of a plugin, what it returns comes back here
  async call<Result = unknown>(name: string, params: Record<string, unknown> = {}): Promise<Result> {
    const answer = (await this.auth.call("plugins.call", { name, params }, false)) as { result: Result };

    return answer.result;
  }
}
