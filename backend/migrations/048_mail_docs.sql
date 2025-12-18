-- The configuration page tells about the mail server, a text the admin changed by hand stays as it is
UPDATE docs SET body = replace(body, $old$## Google sign in for the panel$old$, $new$## Mail

Accounts of the panel get mails: a welcome after signing up, every sign in with its address, pre-registrations and what the admin decided, new and deleted games, changes to how players sign in, a new plan and a hold. A mail waits in the database and goes out in the background, a mail server that is away gets it later. Without a host no mail goes out, the log says which ones.

| Variable | Default | Meaning |
| --- | --- | --- |
| `ANTEIKU_SMTP_HOST` | | The mail server, empty sends no mail |
| `ANTEIKU_SMTP_PORT` | `587` | 587 with STARTTLS, 465 with TLS |
| `ANTEIKU_SMTP_SECURITY` | `starttls` | `starttls`, `tls` or `none`, none only for a mail server on the same machine |
| `ANTEIKU_SMTP_USERNAME`, `ANTEIKU_SMTP_PASSWORD` | | Sign in to the mail server |
| `ANTEIKU_MAIL_FROM` | `Anteiku <no-reply@anteiku.app>` | The sender |
| `ANTEIKU_MAIL_REPLY_TO` | | Where answers go, like `support@anteiku.app` |

Mails are in the language of the site. Every mail has an `X-Anteiku-Mail` header with its kind, like `welcome` or `signed_in`, for filters.

## Google sign in for the panel$new$), updated_at = now()
WHERE slug = 'configuration';
