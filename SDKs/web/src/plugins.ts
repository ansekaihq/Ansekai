import type { Auth } from "./auth.js";

// The Plugins module, code that runs on the server where players can't change it
export class Plugins {
  private readonly auth: Auth;
  private readonly lanes = new Map<string, string>(); // Functions of plugins with their own settings, they keep to their own connection

  constructor(auth: Auth) {
    this.auth = auth;
  }

  // Run a function of a plugin, what it returns comes back here
  async call<Result = unknown>(name: string, params: Record<string, unknown> = {}): Promise<Result> {
    const answer = (await this.auth.call("plugins.call", { name, params }, false, {
      lane: this.lanes.get(name),
      onLane: (lane) => {
        if (lane) {
          this.lanes.set(name, lane);
        } else {
          this.lanes.delete(name);
        }
      },
    })) as { result: Result };

    return answer.result;
  }
}
