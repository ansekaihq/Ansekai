-- Programs whose way back is no address go, with what waits for them: a list that was cut at a comma could hold a piece that was never checked
DELETE FROM oauth_requests WHERE redirect_uri ~* '^\s*(javascript|data|vbscript|blob|file|about):' OR redirect_uri ~ '[[:space:][:cntrl:]"{}\\]';
DELETE FROM oauth_clients c WHERE EXISTS (SELECT 1 FROM unnest(c.redirect_uris) AS uri
    WHERE uri ~* '^\s*(javascript|data|vbscript|blob|file|about):' OR uri ~ '[[:space:][:cntrl:]"{}\\]');
