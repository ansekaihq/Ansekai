-- Members call each other over TCP, QUIC or HTTP, the cluster page and the configuration say how
UPDATE docs SET body = replace(body, $old$- The UDP port of gossip (`ANTEIKU_GOSSIP_PORT`, 4004) must be open between members.$old$, $new$- The UDP port of gossip (`ANTEIKU_GOSSIP_PORT`, 4004) must be open between members.
- The peer port (`ANTEIKU_PEER_PORT`, 4006) takes the calls of members on TCP and on UDP for QUIC, open both between members. Gossip tells every member the port of the others.

## Calls between members

A member calls another one for rooms on other servers, for the games of their homes and for the beats of rooms. The Network page of the admin side picks how:

| Transport | How |
| --- | --- |
| TCP | One connection to each member that stays open, the calls go on it side by side. It starts with a hello that proves both sides know the key of gossip, then every frame is sealed with ChaCha20-Poly1305 and a key made from it |
| QUIC | One QUIC connection to each member, every call on its own stream so a slow one holds no other back. The certificate is checked like HTTPS checks it. Better between regions that lose packets |
| HTTP | HTTPS with connections that stay open |

TCP is the default. A call is the same request it would be over HTTP, with its signature and its ticket, so the routes don't know the difference. A call that can't go the picked way, like when the peer port is closed, takes HTTP and the member rests ten seconds before it is tried again. A file upload or download always takes HTTP. The Network page counts the calls of each transport, their average time and how many went over HTTP. Nodes switch the next time they ask the main for the key of gossip, within a minute.$new$),
    updated_at = now()
WHERE slug = 'cluster';

UPDATE docs SET body = replace(body, $old$| `ANTEIKU_GOSSIP_PORT` | `4004` | UDP port of the health checks between members, open it between the machines |$old$, $new$| `ANTEIKU_GOSSIP_PORT` | `4004` | UDP port of the health checks between members, open it between the machines |
| `ANTEIKU_PEER_PORT` | `4006` | TCP and UDP port where other members call this server, open both between the machines. `0` leaves members on HTTP |$new$),
    updated_at = now()
WHERE slug = 'configuration';
