-- A browser can't open TCP or UDP, a module that wants one of them names what browsers take instead, WebTransport first when both are on
ALTER TABLE game_modules ADD COLUMN IF NOT EXISTS browser_modes text[] NOT NULL DEFAULT '{webtransport,websocket}';
ALTER TABLE game_modules DROP CONSTRAINT IF EXISTS game_modules_browser_modes_check;
ALTER TABLE game_modules ADD CONSTRAINT game_modules_browser_modes_check
    CHECK (cardinality(browser_modes) BETWEEN 1 AND 2 AND browser_modes <@ ARRAY['webtransport', 'websocket']::text[]);
