-- The admin side page tells what a shared link and a search engine show, a text the admin changed by hand stays as it is
UPDATE docs SET
    body = replace(body,
        $old$## Games on the landing$old$,
        $new$## Search and sharing

The **Search and sharing** section of **Landing page** holds the title and the description that search engines and shared links show, in every language. A link to the site on Discord, X or Slack opens into a card with them and a picture drawn from the title of the landing and the island of its hero. With the section hidden, or on a private site, search engines are asked not to list the site.

The site also answers `/robots.txt`, which keeps the panel and the API out of search engines, and `/sitemap.xml` with the landing. Both use the address the site was opened on, so a proxy in front of it has to pass the `Host` header, and `X-Forwarded-Proto` when the site isn't on HTTPS.

## Games on the landing$new$),
    updated_at = now()
WHERE slug = 'admin-side';
