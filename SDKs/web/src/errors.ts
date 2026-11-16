import type { LiveProtocol, Protocol } from "./transport.js";

const messages: Record<string, string> = {
  invalid_key: "The game key is wrong.",
  invalid_email: "Enter a valid email address.",
  invalid_password: "Use a password of 8 to 128 characters.",
  invalid_credentials: "Wrong email or password.",
  email_taken: "This email already has an account in this game.",
  method_disabled: "This sign in method is off for this game.",
  not_signed_in: "No player is signed in.",
  token_expired: "The session of this player is over, sign in again.",
  rate_limited: "Too many requests, wait and try again.",
  ip_blocked: "This address can't reach the module.",
  sdk_disabled: "This module is closed to game clients.",
  invalid_key_name: "Use 1 to 128 letters, digits and _ - . : in a key.",
  invalid_value: "This value can't be saved.",
  invalid_amount: "The amount has to be a number.",
  invalid_version: "The version has to be a positive whole number.",
  invalid_player: "The player id is wrong.",
  value_too_large: "A value can be 12 KB at most.",
  too_many_keys: "A player can have 100 keys at most.",
  version_conflict: "This key changed after it was read.",
  not_a_number: "Only a number can be incremented.",
  read_only_key: "Only the server can change this key.",
  not_your_data: "Only the player of this data can change it.",
  invalid_path: "Use parts of letters, digits and _ - . : between slashes.",
  path_not_found: "This path has no value.",
  read_only_path: "Game clients can't change this path.",
  too_many_paths: "This game has too many paths.",
  too_many_subscriptions: "A connection can listen to 32 paths at most.",
  live_connection_needed: "This needs a WebSocket, TCP or UDP connection.",
  storage_full: "The room of this game's plan is full.",
  rpc_not_found: "No live plugin offers this function.",
  plugin_error: "The plugin failed, the logs in the panel say why.",
  plugin_timeout: "The plugin ran out of time.",
  plugin_out_of_memory: "The plugin ran out of memory.",
  wrong_connection: "This module only takes another connection, and this client can't reach it.",
  invalid_file: "The file id is wrong.",
  file_not_found: "This file isn't there, or this player can't see it.",
  invalid_file_name: "Use 1 to 255 characters in a file name, without control characters, quotes or backslashes.",
  invalid_content_type: "The content type is not valid.",
  invalid_access: "Access is private, players or public.",
  invalid_folder: "Use up to 16 folders of 1 to 100 characters between slashes, without . or .. as a name.",
  invalid_expiry: "A link lives from 1 second to 7 days.",
  file_too_large: "This file is bigger than the game allows.",
  too_many_files: "This player has as many files as the game allows.",
  uploads_disabled: "Players can't upload files in this game.",
  not_your_file: "Only the player of this file can change it.",
  link_expired: "This link is over or it was changed.",
  invalid_range: "This range is outside of the file.",
  storage_failed: "The server couldn't reach its disk, try again.",
  aborted: "The transfer was stopped.",
  network_error: "Can't reach the server.",
  timeout: "The server took too long to answer.",
};

// Everything the SDK throws, code is for programs and message is for people
export class AnsekaiError extends Error {
  readonly code: string;
  readonly status: number;
  readonly retryAfter: number; // Seconds, zero if the server didn't say
  protocol?: Protocol; // The connection that the module wants, a refused call can say this too
  browser?: LiveProtocol[]; // What a browser takes for the TCP or UDP of the module, in order
  lane?: string; // The call has a road of its own, a refused call can say this too

  constructor(code: string, status = 0, retryAfter = 0) {
    super(messages[code] ?? `The server said ${code}.`);

    this.name = "AnsekaiError";
    this.code = code;
    this.status = status;
    this.retryAfter = retryAfter;
  }
}
