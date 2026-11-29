-- How far the home of the game is doesn't slow a room, with what was measured
UPDATE docs SET body = replace(body, $old$A trip to the home of the game takes longer than a tick, so the server of the room keeps what the room uses close:$old$, $new$Between regions a trip from the server of the room to the home of the game takes 100 to 300 ms, a tick of 128 a second has 7.8 ms. The ticks of a room never wait for that trip: the server of the room keeps what the room uses close and sends its changes on its own.

Measured with 200 ms between the two servers and 5 % of the packets lost, 15 players and every tick reading and writing Player Data, the Realtime Database and a counter of the Cache:

| | |
| --- | --- |
| Ticks a second, of 128 | 128 |
| The longest time between two ticks | 10 to 25 ms |
| A change made on the home, seen by the room | about half a second |
| Steps lost or counted twice | none |

What a player feels in a room is the distance between the player and the server of the room, not the home of the game. Open rooms in the region of the players, the game can stay where it is.

How each kind of call behaves:$new$),
    updated_at = now()
WHERE slug = 'rooms';
