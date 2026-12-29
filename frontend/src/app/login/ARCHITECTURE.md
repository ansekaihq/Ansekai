# Architecture of the login module (`frontend/src/app/login`)

Words: Ansekai = the game backend platform; the panel = its Next.js web app; a ticket = a token the backend gives after a step that needs a code; second factor = an authenticator app code; pre-registration = a site mode where sign up only leaves a request.

Detail per function: [part 1](../../../../guide/en/frontend-app-login/part-1.md). Index: [README](../../../../guide/en/frontend-app-login/README.md). Turkish: [ARCHITECTURE.tr.md](ARCHITECTURE.tr.md).

## Parts and how they talk

```
 browser --GET /login--> page.tsx (server)
                           |- LeaveIfSignedIn --getCurrentUser()--> redirect if signed in
                           |- Logo
                           '- Form --getSite()--> <AuthForm words mascot signUpOpen preRegistration>
                                                        |  (client, auth-form.tsx)
                                                        |--step "second"--> CodeWindow, CodeBoxes (second-step.tsx)
                                                        |--fetch POST--> /api/auth/* (backend)
                                                        '--irisNavigate--> /dashboard or return address
 login.module.css styles all three .tsx files.
```

- `page.tsx` is a server component. It decides who may see the page (signed in users leave), picks the language and flags from the server settings, and hands them to the form.
- `auth-form.tsx` is a client component. It holds all form state and talks to the backend with `fetch`.
- `second-step.tsx` is a client file with two pieces of the second-factor step, the unlock screen of the admin side uses them too: `CodeBoxes` (six boxes drawn over one transparent input with `inputMode="numeric"`, `autoComplete="one-time-code"`, `maxLength=6`; the sixth digit calls `onFull`, which posts the code at once) and `CodeWindow` (a ring with the seconds left of the 30 s TOTP window, from the device clock, ticking every 250 ms, `role="timer"`).
- `lib/return-to.ts` (outside this module) holds `returnKey`, `safeReturn`, `takeReturn`.

## Main data flows

Sign in or sign up:

```
submit -> send(firstPath, {email,password,displayName[,acceptTerms]})
  answer.secondFactor -> step "second" -> POST /api/auth/login/second {ticket,code}
                         (sixth digit in CodeBoxes sends by itself; recovery mode: a text field and the button)
  answer.code         -> step "code"   -> POST {firstPath}/code {ticket,code[,jam,jamCode]}
  status 202          -> "waiting" card (pre-registration)
  response.ok         -> irisNavigate(takeReturn() ?? "/dashboard")
  error               -> words.errors[answer.error] ?? words.fallback
```

Forgot password:

```
step "forgot" -> POST /api/auth/forgot {email} -> step "reset"
step "reset"  -> POST /api/auth/reset {ticket,code,password} -> ok -> dashboard
```

Google: a plain `<a href="/api/auth/google">`. The backend redirects to Google and back to `/login` with `?error=<code>` or `?second=<64 hex ticket>` (or the session is set and the page redirects).

Return address: `next` in the query -> effect -> `safeReturn` -> `sessionStorage[returnKey]` -> after success `takeReturn()` (read once, then removed).

## State and where it lives

- Memory (React `useState` in `AuthForm`): `mode`, `displayName`, `email`, `password`, `showPassword`, `pending`, `typingPassword`, `error`, `waitingFor`, `step`, `ticket`, `codeFor`, `code`, `notice`, `accepted`, `recovery` (reset by `changeStep`). In `CodeBoxes`: `focused`; in `CodeWindow`: `left`. Lost on reload.
- Browser `sessionStorage`: only the return address (`returnKey`). Wrapped in try/catch.
- URL: `error`, `second`, `next`. The `second` ticket is removed from the address bar with `history.replaceState`.
- Server settings: `getSite()` gives `language`, `signUp`, `preRegistration`.
- Database and files: none here. The backend owns accounts and sessions.

## Threads and locks

None in this module. Only the browser event loop. `pending` is set during a `fetch`; submit buttons are `disabled` while it is true, which blocks double submit. The "again" and form buttons are not otherwise locked (unclear: whether a fast double click on the first submit can send twice before `pending` renders).

## How it fails and recovers

- Network failure: `fetch` throws, `words.offline` is shown, `pending` is reset, the user can retry.
- Body not JSON: `answer` is `null`, so `words.fallback` is shown unless the status is 202 or ok.
- Backend error code: mapped through `words.errors`; on the `second` step `wrong_code` and `code_expired` use `words.secondWrong` / `words.secondExpired`. After a failed send on the `second` step outside recovery mode the code is cleared, so the six boxes start empty.
- `sessionStorage` blocked: ignored, the return address is simply lost.
- Device clock wrong: `CodeWindow` shows a wrong count; nothing sent depends on it.
- Success: `pending` stays true on purpose while the page leaves.
- A ticket that expired: the user goes back (`changeStep`) and signs in again.

## Security boundaries

- Trusts: the backend for all decisions. The form only follows its answers.
- Checks on the client: `safeReturn` (only `/connect?request=<uuid>`, `/jam/<name>` with or without `?code=`, and `/dashboard/jams` with or without `?jam=` and `&code=`, see [return-to.ts](../../../../guide/en/frontend-lib/part-2.md#export-function-safereturnvalue)), the `second` query must match `^[0-9a-f]{64}$`. This is the guard against open redirects.
- Input limits (`maxLength`, `minLength`, `pattern`) are only browser attributes, not a gate. The backend must check them.
- Password is never stored outside React state; it is cleared after forgot and after a 202.
- Texts with `{email}` are inserted as React text, not HTML.

## Performance limits

Small page: one server settings read and one session check per visit, both inside `Suspense` so the shell shows first. The mascot image is `priority`. One `fetch` per step. `CodeWindow` runs one 250 ms interval while the second step is shown. (unclear: any measured numbers; none are in the code.)

## How it is tested

No unit test file in the frontend for this module. The backend routes it calls are covered by the Python e2e tests in `Ansekai/backend/tests/e2e/`, mainly `security.py` (login, second factor tickets, recovery codes), plus `accounts.py` and `website.py`.

## How to add / change

1. New text: add the key in both `english.login` and `turkish.login` in `frontend/src/lib/i18n.ts`, then use `words.<key>`. The second step uses `secondTitle`, `secondOpen`, `secondApps`, `secondLeft`, `secondDigits`, `secondRecovery`, `secondRecoveryText`, `secondUseRecovery`, `secondUseApp`, `secondWrong`, `secondExpired`, `signIn`. Second-step look: the boxes and the window are in `second-step.tsx`, their classes (`from`, `window`, `boxes`, `box`, `boxFilled`, `boxCurrent`, `boxInput`) in `login.module.css`, with reduced-motion rules at the end of its media block.
2. New backend error code: add it to `login.errors` in both languages.
3. New step: add to `type Step`, add a JSX branch in `AuthForm`, pass a `codeStep` to `send`, extend `submitCode`, add CSS in `login.module.css`.
4. Another return address: edit `safeReturn` in `lib/return-to.ts`, keep it strict.
5. New provider: add a plain `<a href="/api/auth/<provider>">` next to the Google link; the backend must redirect back with the codes already handled.
6. Before changing page conventions read `frontend/AGENTS.md` (this Next.js version differs; `searchParams` is a Promise).
