import { AnteikuError } from "/dist/index.js";

const message = document.querySelector("#message");
const activity = document.querySelector("#activity");
const maxLines = 40;

export function element(tag, className = "", text = "") {
  const node = document.createElement(tag);

  node.className = className;
  node.textContent = text; // Text from other players stays text, it can never become a tag

  return node;
}

export function say(text, tone = "") {
  message.textContent = text;
  message.className = tone;
}

// The SDK writes a message for people, a wait from the rate limit is added here
export function sayError(error) {
  if (!(error instanceof AnteikuError)) {
    say("Something went wrong.", "bad");
    return;
  }

  say(error.retryAfter > 0 ? `${error.message} Try in ${error.retryAfter} seconds.` : error.message, "bad");
}

// Everything the SDK does shows up here, so the site explains itself
export function log(text) {
  const line = element("li", "", text);

  line.prepend(element("time", "", new Date().toLocaleTimeString()));
  activity.prepend(line);

  while (activity.children.length > maxLines) {
    activity.lastChild.remove();
  }
}

// Run a call with its button off, so a double click can't send it twice
export async function busy(button, call) {
  button.disabled = true;

  try {
    await call();
  } catch (error) {
    sayError(error);
  }

  button.disabled = false;
}
