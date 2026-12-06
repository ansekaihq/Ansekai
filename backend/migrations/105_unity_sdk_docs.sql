-- The Unity package is out: its page is shown and the pages around it name it
UPDATE docs SET published = true WHERE slug = 'unity-sdk';

UPDATE docs SET body = replace(replace(replace(replace(body,
    '| [Native](native-sdk) | C and C++ |',
    '| [Unity](unity-sdk) | C# | Unity 2021.3 and newer on Windows, macOS, Linux, Android, iOS and WebGL | Every connection, a WebGL build takes the connections of a browser | Package Manager, from git |
| [Native](native-sdk) | C and C++ |'),
    '- A game made in Godot: the Godot SDK, it wraps the native SDK so nothing else has to be installed.',
    '- A game made in Godot or Unity: the SDK of its engine, it wraps the native SDK so nothing else has to be installed. A WebGL build of Unity runs the Web SDK inside, see its page.'),
    'An SDK that names itself in its calls, like Godot, is refused',
    'An SDK that names itself in its calls, like Godot, Unity and a WebGL build of Unity, is refused'),
    'because the Web SDK starts there',
    'because the Web SDK and WebGL builds of Unity start there')
WHERE slug = 'sdks';

UPDATE docs SET body = replace(body,
    '- [Godot SDK](godot-sdk) is the plugin for Godot 4.5 and newer.',
    '- [Godot SDK](godot-sdk) is the plugin for Godot 4.5 and newer.
- [Unity SDK](unity-sdk) is the package for Unity 2021.3 and newer, WebGL builds included.')
WHERE slug = 'introduction';

UPDATE docs SET body = replace(body,
    'Godot has an SDK of its own on top of it, [Godot](godot-sdk).',
    'Godot and Unity have SDKs of their own on top of it, [Godot](godot-sdk) and [Unity](unity-sdk).')
WHERE slug = 'native-sdk';

UPDATE docs SET body = replace(body,
    'A game made in Godot or in C++ installs the SDK of its engine instead, see [SDKs](sdks).',
    'A game made in Godot, Unity or C++ installs the SDK of its engine instead, see [SDKs](sdks).')
WHERE slug = 'getting-started';
