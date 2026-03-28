-- Modules ask for a delivery guarantee, the connection of the client decides the protocol
ALTER TABLE game_modules DROP CONSTRAINT game_modules_protocol_check;
ALTER TABLE game_modules RENAME COLUMN protocol TO delivery;
UPDATE game_modules SET delivery = 'reliable';
ALTER TABLE game_modules ALTER COLUMN delivery SET DEFAULT 'reliable';
ALTER TABLE game_modules ADD CONSTRAINT game_modules_delivery_check
    CHECK (delivery IN ('reliable', 'reliable_unordered', 'sequenced', 'unreliable'));
