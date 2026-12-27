import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "A login needs a server that keeps the accounts and checks the passwords, because the multiplayer of Godot only opens a connection and can't tell who somebody is. With Ansekai a new player starts as a guest with one call, and adds an email and a password later without losing anything. The code below does both.",
  sections: [
    {
      heading: "Do you need accounts at all?",
      blocks: [
        { text: "Not always. A game for one player, or one among friends on the same network, can keep its data in `user://` and ask for a name. You need accounts when progress has to follow the player to another device, when others must not be able to pretend to be somebody, or when the server keeps things of value such as gold and ranks." },
      ],
    },
    {
      heading: "Step 1: Set up the game in the panel",
      blocks: [
        {
          steps: [
            "Create a game on ansekai.dev or on your own server. A new account on ansekai.dev is a request first, and we let people in by hand at the moment.",
            "Open Authentication and add Guest and Email and password.",
            "Open the Tokens tab in the settings of Authentication and set the days to 0, so a session never ends. The default is 30 days. After that a guest without an email can't come back.",
            "Get the plugin from the [releases on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases), copy `addons/ansekai` into your project and turn it on in Project Settings, Plugins. It needs Godot 4.5 or newer.",
            "Copy the game key from the SDK page.",
          ],
        },
      ],
    },
    {
      heading: "Step 2: Guest first, email later",
      blocks: [
        { text: "Make a Control scene with an `AnsekaiClient` node called Ansekai, two `LineEdit` nodes called Email and Password, two buttons called KeepAccount and SignIn, and a `Label` called Status. Turn on Secret for the password field." },
        { label: "GDScript", code: `extends Control

@onready var ansekai: AnsekaiClient = $Ansekai

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "key from the SDK page of the panel"

	$KeepAccount.pressed.connect(keep_account)
	$SignIn.pressed.connect(sign_in)
	ansekai.session_changed.connect(on_session)
	start()

func start():
	# Is somebody signed in on this device already?
	var known = await ansekai.me().done

	if known.ok and known.body.player == null:
		known = await ansekai.guest().done

	show_result(known)

# The guest gets an email and a password and stays the same player
func keep_account():
	show_result(await ansekai.upgrade($Email.text, $Password.text).done)

# The same player on another device
func sign_in():
	show_result(await ansekai.login($Email.text, $Password.text).done)

func show_result(result):
	if result.ok:
		var player = result.body.player
		$Status.text = "Playing as a guest" if player.guest else "Signed in as %s" % player.email
		return

	match result.error:
		"invalid_credentials":
			$Status.text = "Wrong email or password"
		"email_taken":
			$Status.text = "This email has an account, sign in instead"
		"token_expired":
			$Status.text = "Please sign in again"
		"rate_limited":
			$Status.text = "Too many tries, wait %d seconds" % result.retry_after
		_:
			$Status.text = result.error   # like "invalid_email" or "network_error"

func on_session(reason, player, error):
	if reason == AnsekaiClient.ANSEKAI_SESSION_ENDED:
		$Status.text = "Please sign in again"` },
        { text: "We ran this code in Godot 4.7.2 against Ansekai 1.20.1 in December 2026, with one player on two clients." },
      ],
    },
    {
      heading: "Three things to get right",
      blocks: [
        {
          list: [
            "Ask `me()` before `guest()`. Every call of `guest()` makes a new player. The session is kept in `user://ansekai.json` and is there again at the next start.",
            "Use upgrade for a guest, not register. With upgrade the player keeps the id, the saves and the files. With register a second, empty account is made.",
            "A login changes the player on this device. What the guest before had stays with that guest and isn't merged. Say so before you sign somebody in.",
          ],
        },
      ],
    },
    {
      heading: "Step 3: Show a name",
      blocks: [
        { text: "An account has an id and an email, and no name for others to see. Keep the name in Player Data, where [the saves](/guides/godot-cloud-saves) are too. In the Keys tab of its settings give the key name the access Public, so others can read it." },
        { label: "GDScript", code: `await ansekai.request("data.set", {"key": "name", "value": "Mira"}).done

# On the device of somebody else, with the id of that player
var other = await ansekai.request("data.get", {"key": "name", "playerId": id}).done

if other.ok:
	print(other.body.entry.value)` },
        { text: "Two players can pick the same name, and nobody checks for bad words. If that matters, make the key a Server key and set it from a plugin." },
      ],
    },
    {
      heading: "Step 4: Google sign in",
      blocks: [
        { text: "The game signs in to Google itself, with a Google sign in plugin for Android or iOS, and gets an ID token. Add Google in Authentication, paste your client IDs there, and hand the token over:" },
        { label: "GDScript", code: `# id_token comes from the Google sign in plugin of the platform
await ansekai.google(id_token).done

# Or give it to the guest of this device, who keeps the id
await ansekai.upgrade_google(id_token).done` },
        { text: "Ansekai checks the token with the public keys of Google and never sees a Google password." },
      ],
    },
    {
      heading: "What is taken care of, and what isn't",
      blocks: [
        {
          list: [
            "Wrong passwords are counted. After ten for one player from one address in 15 minutes that address has to wait.",
            "A password has 8 to 128 characters.",
            "A forgotten password needs a mail account of yours: connect one on the Mail page of the game. Then `forgot_password(email)` mails the player a code, and `reset_password(ticket, code, password)` takes it with the ticket of the answer. Without one you give a new password in the panel, under Users. It is shown once.",
            "Players can't delete their account from the game. You do it in the panel, and their data goes with it.",
            "There is no sign in with Steam, Apple, Discord or consoles. If you need Steam, [Epic Online Services](/compare/epic-online-services) can take Steam accounts.",
          ],
        },
      ],
    },
  ],
  questions: [
    { question: "Can Godot do logins without a server?", answer: "No. A connection between two players says nothing about who they are, and a password check on the player's own machine can be changed. Something you control has to keep the accounts." },
    { question: "Are the passwords safe on the way?", answer: "With an https address, yes. The plugin sends them over TLS with its own list of trusted certificates. Never ship a game with `insecure_tls` turned on." },
    { question: "What happens to guests who never come back?", answer: "They stay until you turn on Guest cleanup in Authentication. It deletes guests that nobody saw for the number of days you pick, 30 at least, with their saves and files. Players with an email or a Google account stay." },
    { question: "Can my own game server check who a player is?", answer: "Yes. Pick JWT (EdDSA) or PASETO v4 in the Tokens tab. Your server checks the token with the public key that the panel shows." },
  ],
  related: ["/engines/godot", "/guides/godot-cloud-saves", "/guides/godot-matchmaking", "/compare/epic-online-services", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "Ansekai docs: authentication, tokens and guest cleanup", url: "https://docs.ansekai.dev/authentication" },
    { name: "Ansekai docs: Godot SDK", url: "https://docs.ansekai.dev/godot-sdk" },
    { name: "Ansekai docs: Player Data and its rules", url: "https://docs.ansekai.dev/player-data" },
    { name: "Releases of the Godot plugin", url: "https://github.com/ansekaihq/Ansekai-Godot/releases" },
    { name: "Godot forum: why a multiplayer connection is no login", url: "https://forum.godotengine.org/t/multiplayer-x-user-log-in/142052" },
    { name: "Epic: who can sign in to Epic Online Services", url: "https://dev.epicgames.com/docs/epic-online-services/eos-overview" },
  ],
};

export default page;
