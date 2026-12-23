-- What an account used above its plan in a month under a limit it lowered later: that part stays owed, a lower limit only holds what comes after it
CREATE TABLE overage_floors (
    user_id UUID NOT NULL REFERENCES users (id) ON DELETE CASCADE,
    month TEXT NOT NULL,
    cents BIGINT NOT NULL CHECK (cents >= 0),
    PRIMARY KEY (user_id, month)
);

UPDATE docs SET body = body || $new$

## When a card is refused

A charge for use above the plan is tried again a few times. After the second refusal the use above the plan stops until it is paid: the games go on with what the plan has. The **Account** page shows what is open: change the card on the **Plans** page and press **Try again**. A payment that was taken back through the bank stops it too, until the bank gives it back: a card can't pay that one. A lower overage limit holds what comes after it, what was used before stays owed.
$new$, updated_at = now()
WHERE slug = 'plans-and-billing' AND body NOT LIKE '%## When a card is refused%';
