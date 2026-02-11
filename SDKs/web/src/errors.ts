const messages: Record<string, string> = {
  invalid_key: "The game key is wrong.",
  invalid_email: "Enter a valid email address.",
  invalid_password: "Use a password of 8 to 128 characters.",
  invalid_credentials: "Wrong email or password.",
  email_taken: "This email already has an account in this game.",
  method_disabled: "This sign in method is off for this game.",
  wrong_mode: "The Auth module of this game doesn't use HTTP, change it in the panel.",
  not_signed_in: "No player is signed in.",
  rate_limited: "Too many requests, wait and try again.",
  ip_blocked: "This address can't reach the module.",
  network_error: "Can't reach the server.",
  timeout: "The server took too long to answer.",
};

// Everything the SDK throws, code is for programs and message is for people
export class AnteikuError extends Error {
  readonly code: string;
  readonly status: number;
  readonly retryAfter: number; // Seconds, zero if the server didn't say

  constructor(code: string, status = 0, retryAfter = 0) {
    super(messages[code] ?? `The server said ${code}.`);

    this.name = "AnteikuError";
    this.code = code;
    this.status = status;
    this.retryAfter = retryAfter;
  }
}
