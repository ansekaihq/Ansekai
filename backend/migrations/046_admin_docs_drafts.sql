-- Pages for whoever runs the server go back to drafts, the docs site is for the people who make games
-- The admin still reads and edits them under Docs, and can publish any of them again
UPDATE docs SET published = false, updated_at = now() WHERE slug IN ('admin-side', 'writing-docs', 'installing', 'configuration', 'cluster');

-- A published page doesn't link to a draft, and the part only an admin can act on goes
UPDATE docs SET body = replace(body, $old$, see [Rooms](rooms) and [Running on many servers](cluster).$old$, $new$, see [Rooms](rooms).$new$), updated_at = now()
WHERE slug = 'how-it-works';

UPDATE docs SET body = replace(body, $old$

## A server of your own

Anteiku is open source. The admin of a server can give every account the unlimited plan on the **Site** page of the admin side, then the plans page and payments disappear. The admin can also give a plan to one account from the **Users** page of the admin side.$old$, ''), updated_at = now()
WHERE slug = 'plans-and-billing';
