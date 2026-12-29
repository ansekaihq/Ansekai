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

// The same for an address of ours
export const readyErrors: Record<string, string> = {
  invalid_name: "3 to 32 letters, digits and single hyphens. It starts and ends with a letter or a digit.",
  name_reserved: "This name could be mistaken for somebody else. Pick one that sounds like your game.",
  name_taken: "Another game has this name already.",
  sender_name_closed: "This name could be mistaken for somebody else. Put the name of your game into it.",
  invalid_reply_to: "Answers can only go to a mail address.",
  reply_to_unknown: "Answers can only go to you or to a tester who said yes.",
  only_tests: "Your plan only sends tests from here. Players get mails on a paid plan that has them.",
  ready_off: "Addresses from Ansekai are turned off right now.",
  main_away: "Our main server didn't answer. Try again in a minute.",
  own_address: "You get tests already.",
  invalid_address: "That is no mail address.",
  too_many_testers: "Ten testers are the most.",
  too_many_invites: "Ten invitations a day are the most. Try again tomorrow.",
  invited_today: "This address got an invitation today already. Try again tomorrow.",
  tester_refuses: "This person doesn't want test mails.",
  mail_off: "Invitations can't go out right now. Try again later.",
  invalid_wanted: "Ask for more than you have now.",
  invalid_purpose: "Tell us in a sentence what they are for.",
  too_many_requests: "Too many changes in an hour. Try again later.",
};

// Why a test didn't even start
export const testErrors: Record<string, string> = {
  too_many_requests: "Too many tests in an hour. Try again later.",
  test_waits: "The last test is still on its way.",
  over_limit: "The use of this month reached your limit, and a test costs like every mail from here. Your own mail accounts go on.",
  invalid_address: "That is no mail address.",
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
  no_tester: "This address isn't one of your testers.",
  tester_full: "This tester got five tests in the last 24 hours. Try again later.",
  tests_full: "You sent all the tests of a day. Try again later.",
  day_full: "All mails of a day are used up.",
  total_full: "Everybody together sent a lot today. It goes on by itself in a while.",
  stopped: "Mails from this address are stopped.",
  plan: "Your plan only sends tests from here.",
  bounced: "This address doesn't exist, the last mail to it came back.",
  returned: "The last mail to this address came back. Try again in three days, or look at what its server says.",
  complained: "This person called one of your mails spam and gets no more of them.",
  mail_too_large: "The mail is too large. Smaller pictures help.",
  no_address: "This game has no address from Ansekai any more.",
  no_answer: "It was sent and nobody confirmed it. Look into the inbox.",
  too_many: "This player got too many codes in a short time.",
  not_verified: "This player didn't prove their email yet.",
  main_away: "Our main server didn't answer. It goes on by itself.",
  amazon_away: "Amazon, which carries these mails, doesn't answer. It goes on by itself.",
  our_trouble: "Something on our side stops these mails. It goes on by itself once we fixed it.",
  held: "Mails wait a moment on our side. It goes on by itself.",
  off: "Addresses from Ansekai are turned off right now.",
  unchecked: "Mails wait until a check on our side came back. It goes on by itself.",
  starting: "Our server just started, mails follow in a moment.",
  pace: "A lot goes out right now, yours follow in a moment.",
  game_stopped: "This game is stopped, so nothing goes out.",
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
