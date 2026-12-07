-- The Unity package 1.0.1: the tag to install, and what each platform needs or doesn't
UPDATE docs SET body = replace(replace(body,
    '#upm/v1.0.0',
    '#upm/v1.0.1'),
    'iOS links its library into the app, so nothing is loaded there.',
    'iOS links its library into the app, so nothing is loaded there. An Android build asks for the internet by itself: the package turns on **Internet Access** when it builds, Unity only does that for its own networking. The Windows library carries its C++ runtime, a player needs no Visual C++ redistributable.')
WHERE slug = 'unity-sdk';
