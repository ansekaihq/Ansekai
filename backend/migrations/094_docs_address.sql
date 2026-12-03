-- The docs are read by those who use this service, the examples name its address instead of a made up one
UPDATE docs SET body = replace(replace(replace(replace(body,
    'https://your-server.example', 'https://ansekai.dev'),
    'https://your-server', 'https://ansekai.dev'),
    'https://play.example.com', 'https://ansekai.dev'),
    'https://your-site', 'https://ansekai.dev')
WHERE body LIKE '%your-server%' OR body LIKE '%play.example.com%' OR body LIKE '%your-site%';
