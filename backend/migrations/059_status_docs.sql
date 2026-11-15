-- The admin side page tells about the status of the landing, its incidents and the heartbeat, a text the admin changed by hand stays as it is
UPDATE docs SET
    body = replace(replace(replace(body,
        $old$| Site | Whether signing in and signing up to the panel are open, pre-registration, and the unlimited plan for everyone |$old$,
        $new$| Site | Whether signing in and signing up to the panel are open, pre-registration, the unlimited plan for everyone, the address of the docs and of the heartbeat |$new$),
        $old$| Pre-registrations | People who asked for an account while pre-registration is on, approve or reject them |$old$,
        $new$| Pre-registrations | People who asked for an account while pre-registration is on, approve or reject them |
| Incidents | The outages, maintenance and notices the status of the landing shows |$new$),
        $old$## Private and public$old$,
        $new$## Status

The **Last 90 days** card of the landing is real. Every minute the main server checks each region of the network: a region is up while one of its servers answers gossip. Each day keeps how many minutes were checked and how many of them were down, the uptime is the share of the minutes that were up over the 90 days.

Outages open by themselves:

- A region that is down for two checks in a row opens an outage, it closes when the region answers again.
- Minutes the main server wasn't running count as down for every region, and open an outage that is already closed. A gap shorter than three minutes, like a restart, isn't counted.

**Incidents** on the admin side lists them, the open ones first. An outage the server opened takes a title and a note from you, its times stay as they were measured. Maintenance and notices are yours: write a title, a note, the region it is about or none for all, when it started and when it ended. Leave the end empty while it goes on, an open outage turns the card to **Some regions are down** and open maintenance to **Maintenance in progress**. Only outages count in the card as incidents and for the longest one.

## Heartbeat

The main server can't tell anyone it stopped. With a **Heartbeat address** in **Site**, it calls that address every few seconds, a service like Healthchecks or Better Stack warns you when the calls stop. Leave it empty to turn it off. The address stays on the admin side, the site never shows it.

## Private and public$new$),
    updated_at = now()
WHERE slug = 'admin-side';
