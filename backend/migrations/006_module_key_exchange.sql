-- More ciphers, and how the key of a session is agreed on
ALTER TABLE game_modules DROP CONSTRAINT game_modules_encryption_check;
ALTER TABLE game_modules ADD CONSTRAINT game_modules_encryption_check
    CHECK (encryption IN ('chacha20_poly1305', 'aes_256_gcm', 'aes_128_gcm', 'aes_256_gcm_siv', 'aes_128_gcm_siv', 'aria_256_gcm'));
ALTER TABLE game_modules ADD COLUMN key_exchange TEXT NOT NULL DEFAULT 'tls'
    CHECK (key_exchange IN ('tls', 'ml_kem_512', 'ml_kem_768', 'ml_kem_1024'));
