-- The admin can forget a member whose disk is gone, its name stays free for a fresh install
UPDATE docs SET body = replace(body, $text$Its games stay on it and can't be reached.$text$, $text$Its games stay on it and can't be reached.
- **The admin can forget a member** whose disk is gone. It leaves like a member taken out and the others get new keys, but its name stays free, so a fresh install joins under it again. A name that is taken never joins without the secret of its member otherwise.$text$) WHERE slug = 'cluster';
