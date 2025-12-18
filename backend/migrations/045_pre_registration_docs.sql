-- The admin side page tells about pre-registration, a text the admin changed by hand stays as it is
UPDATE docs SET
    body = replace(replace(replace(body,
        $old$| Site | Whether signing in and signing up to the panel are open, and the unlimited plan for everyone |$old$,
        $new$| Site | Whether signing in and signing up to the panel are open, pre-registration, and the unlimited plan for everyone |$new$),
        $old$| Users | Every account with its games. Hold an account for a while or for good, give it a plan |$old$,
        $new$| Users | Every account with its games. Hold an account for a while or for good, give it a plan |
| Pre-registrations | People who asked for an account while pre-registration is on, approve or reject them |$new$),
        $old$## Private and public$old$,
        $new$## Pre-registration

With **Pre-registration** on in **Site**, nobody gets an account by signing up. The form becomes a waitlist:

1. Someone fills in the sign up form, or comes with Google for the first time. Anteiku keeps the request with the name and the password they picked, no account is made and nobody is signed in.
2. The request shows under **Pre-registrations** on the admin side, with the way it came in.
3. **Approve** makes the account with the password from the form, or with the Google account that asked. They sign in like everyone else from then on.
4. **Reject** turns the request away. Rejected people can't ask again, but **Approve anyway** still lets them in later.

Until then, signing in tells them that the request waits or was rejected. Only someone with the right password learns that, anyone else gets the usual wrong password answer. Asking again while a request waits only updates its name and password.

Pre-registration needs **New accounts** on, with new accounts off nobody can ask. Turning pre-registration off lets sign ups make accounts at once again, the requests that came in stay on their page.

## Private and public$new$),
    updated_at = now()
WHERE slug = 'admin-side';
