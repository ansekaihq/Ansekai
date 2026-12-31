# Architecture of `frontend/src/app/setup`

Details per function: [guide/en/frontend-app-setup/part-1.md](../../../../guide/en/frontend-app-setup/part-1.md). Index: [README](../../../../guide/en/frontend-app-setup/README.md).

## Parts

- `page.tsx`: server component. Draws `Logo` and, inside `Suspense`, `Setup`, which reads `getSite()` and draws `<SetupForm needsToken/>`. No state, no checks.
- `setup-form.tsx`: client component (`"use client"`). All state, all screens, all `fetch` calls.
- `setup.module.css`: styles. `page.tsx` and `setup-form.tsx` also reuse `../login/login.module.css`.
- Outside the folder: `frontend/src/proxy.ts` (who may open `/setup`), `frontend/src/lib/i18n` (texts), `backend/src/site/site.cpp` (the routes).

```
proxy.ts --allows--> page.tsx --renders--> setup-form.tsx --fetch--> backend site.cpp
                                             |  reads texts: dictionaries[language].setup
                                             |  uses: Arrow, SwitchRow, Logo
```

## Data flows

Main:
```
welcome > language > role(+code) > games(+region) > admin > access > [verify] > done
                                                 |        |         |
                                    checkAdmin() |        | finish()| verify()
                                    (local only) |        v         v
                                                 |  POST /api/setup  POST /api/account/email/code
                                                 |   -> user.adminPath, code.ticket
                                                 |  resend(): POST /api/account/email {email,password}
```
Node:
```
welcome > language > role(+code) > games(+region) > node > done
                                                  | join(): POST /api/setup {token, role:"node", code, name, language, region, takesGames}
                                                  v  -> members (shown on done)
```
If `finish` gets no `code.ticket`, the wizard skips `verify` and goes to `done`.

## State

Only React `useState` in `SetupForm` (memory of the browser tab). Nothing is stored in localStorage or cookies by this module. Lost on reload. The password stays in memory until the page closes (`resend` re-sends it). The real data (admin, site settings such as `unlimited`) is stored by the backend in its database.

## Threads and locks

None. It runs in the browser event loop. `pending` blocks double submits (buttons are disabled while a request runs).

## Failure and recovery

- Network error or non-JSON body: `body` becomes `null`, the user sees `words.failed`, and can submit again.
- Known error codes (`invalid_username`, `username_taken`, `invalid_password`, `invalid_email`) return the user to `admin`; `invalid_region` returns to `games` and `wrong_setup_token` to `role`. Other codes show `words.errors[code]` or `words.failed`.
- Reload in the middle: state is lost, the wizard restarts. If setup already finished, `proxy.ts` redirects away.
- Clipboard failure on the final screen is not handled (`copied` just stays false).

## Security boundaries

- This folder trusts the proxy and the backend for "only this machine, only before setup". The page itself would render for anyone who reaches it.
- Browser checks (length, pattern, matching passwords) are comfort only; the backend validates again (see `backend/tests/e2e/website.py`, `test_setup`).
- With `ANSEKAI_SETUP_TOKEN` set the backend takes a setup only with that code; the page asks for it when `/api/site` says `setupToken`.
- The admin path comes from the backend and is shown only on the final screen.

## Performance limits

Small page, no polling, no effects. Three requests at most per path. (unclear: no measured numbers in the code.)

## Tests

No frontend unit tests for this folder. The backend side is covered by `backend/tests/e2e/website.py` (`test_setup`, which calls `POST /api/setup`) and `backend/tests/e2e/network.py` (node join, calls `/api/setup`). (unclear: `alerts.py` and `latency.py` also mention setup; not read in detail.)

## How to add / change

1. **New step on main**: add it to `flows.main`, add a `step === "..."` block, wire `go(...)` and back buttons, add texts in `dictionaries[*].setup`, add the field to state and to the `finish` body, update the backend `setup` in `site.cpp`. Keep `welcome` first and `done` last (`questions` is length minus 2).
2. **New error code**: add `errors` text in every language; add it to the `setStep("admin")`, `"games"` or `"role"` branch in `finish` if it belongs to an earlier step.
3. **New language**: add to `languages` and `dictionaries` in `@/lib/i18n`.
4. **New toggle on `access`**: `useState`, a `SwitchRow`, and the value in the `finish` body.
5. **Change node join**: edit the `join` body and the `members` type; the backend must return `members`.
