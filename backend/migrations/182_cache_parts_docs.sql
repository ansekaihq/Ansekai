-- The parts of the cache get smaller only when the accounts of a server use more of them than there is, a big plan with a few keys takes nothing from the others
UPDATE docs SET body = replace(body,
$old$When the parts of every account together are more than the server has, every part is smaller by as much and the admins hear of it.$old$,
$new$Only what an account uses of its part counts: a big plan with a few keys takes nothing from the others. When the accounts use more of their parts than the server has, every part is smaller by as much and the admins hear of it.$new$), updated_at = now()
WHERE slug = 'cluster';
