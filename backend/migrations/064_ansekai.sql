-- Anteiku is Ansekai now, Kagune is Tsunagi, Kakuhou is Kura and Takatsuki is Ansekai Docs, the pages and the code written before follow
UPDATE docs SET
    title = replace(replace(replace(title, 'Anteiku', 'Ansekai'), 'Kakuhou', 'Kura'), 'Takatsuki', 'Ansekai Docs'),
    body = replace(replace(replace(replace(replace(replace(replace(replace(replace(replace(body,
        'cd Takatsuki', 'cd Docs'),
        'NEXT_PUBLIC_TAKATSUKI_URL', 'NEXT_PUBLIC_DOCS_URL'),
        'Takatsuki', 'Ansekai Docs'),
        'ANTEIKU_', 'ANSEKAI_'),
        'X-Anteiku-', 'X-Ansekai-'),
        'Anteiku', 'Ansekai'),
        'anteiku', 'ansekai'),
        'Kagune', 'Tsunagi'),
        'Kakuhou', 'Kura'),
        'kakuhou', 'kura'),
    updated_at = now()
WHERE body ~* 'anteiku|kagune|kakuhou|takatsuki' OR title ~* 'anteiku|kakuhou|takatsuki';

-- Server code calls the library by its name, anteiku.room becomes ansekai.room
UPDATE plugins SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
UPDATE plugin_versions SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
UPDATE room_templates SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
UPDATE room_template_versions SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
UPDATE loops SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
UPDATE loop_versions SET source = regexp_replace(source, '\manteiku\.', 'ansekai.', 'g') WHERE source ~ '\manteiku\.';
