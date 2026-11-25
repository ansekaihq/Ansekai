-- A code can also prove a new email of an account: the admin is made with a name and adds an email later, Paddle needs one to sell a plan
ALTER TABLE email_codes DROP CONSTRAINT email_codes_purpose_check;
ALTER TABLE email_codes ADD CONSTRAINT email_codes_purpose_check CHECK (purpose IN ('sign_in', 'sign_up', 'reset', 'email'));
