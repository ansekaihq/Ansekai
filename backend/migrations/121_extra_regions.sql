-- A Solo game may open rooms in every region, its use there counts at a multiplier and the balance pays what is above the plan
ALTER TABLE games ADD COLUMN extra_regions BOOLEAN NOT NULL DEFAULT false;

-- Use of Solo above its plan is taken from the balance every hour
ALTER TABLE overage_charges DROP CONSTRAINT overage_charges_reason_check;
ALTER TABLE overage_charges ADD CONSTRAINT overage_charges_reason_check CHECK (reason IN ('week', 'cancel', 'end', 'hour'));

-- Where Solo stops spending its balance, with what is left paying for a smooth stop: regions above the free ones first, then the game
-- They take the place of a floor under zero, a balance never goes below it
ALTER TABLE users ADD COLUMN stop_regions_cents BIGINT NOT NULL DEFAULT 200 CHECK (stop_regions_cents BETWEEN 100 AND 100000);
ALTER TABLE users ADD COLUMN stop_game_cents BIGINT NOT NULL DEFAULT 50 CHECK (stop_game_cents BETWEEN 50 AND 100000);
ALTER TABLE users ADD CONSTRAINT users_stops_check CHECK (stop_regions_cents >= stop_game_cents);
ALTER TABLE users DROP COLUMN balance_floor_cents;
