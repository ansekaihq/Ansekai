-- A player of a registration that Google signs in loses the password of the registration: nobody proved the email when it was made
UPDATE docs SET body = replace(body,
    $text$- A player who registered the same email with a password gets the Google account and can use both.$text$,
    $text$- A player who registered the same email with a password gets the Google account. A registration never proved its email, someone could have registered the address of another person first, so from then on the player signs in with Google: the password of the registration stops working and every session it opened is closed.$text$)
WHERE slug = 'authentication';
