// What the server found out about a mail, in words an owner can act on. The mail server's own text never gets here, only its three digits

export const saveErrors: Record<string, string> = {
  invalid_address: "That is no mail address we can send from. Letters outside of English don't work here.",
  invalid_sender_name: "Leave < > \" \\ and @ out of the name, up to 60 letters.",
  invalid_host: "Use the name of the mail server, like smtp.example.com. An IP address doesn't work.",
  invalid_port: "Mail servers take 465, 587 or 2525 here.",
  invalid_login: "The user name or the password is empty or too long.",
  invalid_per_day: "Tell how many mails your provider takes in a day.",
  password_needed: "Type the password again. It only ever goes to the server it was saved for.",
  address_taken: "This address is connected already.",
  address_of_site: "This domain belongs to Ansekai.",
  too_many_accounts: "Your plan has no room for another address.",
  account_not_found: "This address is gone, load the page again.",
  no_key_file: "This server has no key to lock your password with. Its admin has to run the installer once more.",
  too_many_requests: "Too many changes in an hour. Try again later.",
  region_updating: "The server of this game is being updated. Try again in a few minutes.",
};

// Where it stopped, and what to do about it
const stages: Record<string, string> = {
  connect: "The mail server didn't answer. Check its name and the port.",
  blocked: "This name leads to a private address, no mail goes there.",
  secure: "No safe connection. Try port 465, or 587 when your provider says STARTTLS.",
  certificate: "The certificate belongs to another server name. Use the name your provider gives you.",
  login: "The mail server refused the user name or the password. Gmail and some others want an app password.",
  no_login: "The mail server offers no login we know. It needs PLAIN or LOGIN.",
  sender: "The mail server doesn't let this account send from this address. Verify the address at your provider.",
  recipient: "The mail server refused the recipient. New accounts often only write to verified addresses.",
  data: "The mail server doesn't take mails right now.",
  text: "The mail server refused the mail itself.",
  day_is_full: "Your provider says the account sent enough for today.",
  unsure: "The mail server took the mail and never answered. Look into your inbox.",
  password: "The saved password can't be opened any more. Type it again.",
  written: "This mail couldn't be put together. Save the address again.",
  late: "It took too long. Try again.",
};

export function stageText(stage: string | null, code: number | null): string {
  const text = stages[stage ?? ""] ?? "The mail didn't go out.";

  return code ? `${text} It said ${code}.` : text;
}

// What the plain accounts of a few providers take in a day, a first guess for the field
export function guessPerDay(host: string): number | null {
  const name = host.trim().toLowerCase();

  if (name === "smtp.gmail.com") {
    return 500;
  }

  if (name.endsWith("brevo.com") || name.endsWith("sendinblue.com")) {
    return 300;
  }

  return name.endsWith("resend.com") ? 100 : null;
}
