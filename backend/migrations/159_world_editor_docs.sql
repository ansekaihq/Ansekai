-- A world made in the panel is drawn in its editor: the worlds page tells how

UPDATE docs SET body = replace(body, $old$A world can't be deleted while a template opens its rooms with it.$old$,
  $new$A world made in the panel opens in its **editor**. The bar adds a box, a sphere, a capsule, a cylinder or a ramp where the camera looks; a click picks a shape, and the gizmo moves it (`W`), turns it (`E`) or sizes it (`R`), on steps of 0.5 m and 15° while snap is on. The card of the picked shape takes its name, place, turn and size typed in, and its motion: **Still** for a wall, **Dynamic** for a ball or a crate that falls and gets pushed, **Kinematic** for a door the code moves, each of the last two with the key the code finds it by. `Delete` removes it, `Ctrl` `D` duplicates it and `Ctrl` `Z` takes a step back. **Save** keeps it as the next version, an older version opens again and saved it is the newest.

A world can't be deleted while a template opens its rooms with it.$new$)
WHERE slug = 'worlds';
