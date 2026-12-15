-- The description that link previews show said one SDK for the browser, and only running it yourself
-- It is written where the admin keeps the landing, a description the admin already wrote stays
UPDATE site_settings SET content = content || jsonb_build_object('en',
    COALESCE(content -> 'en', '{}') || jsonb_build_object('seo', COALESCE(content #> '{en,seo}', '{}') || jsonb_build_object('description',
    $text$Matchmaking, lag-compensated rooms, player accounts, cloud saves and realtime data for multiplayer games. Hosted, or open source on your own servers. SDKs for Web, Unity, Godot and native.$text$)))
WHERE content #> '{en,seo,description}' IS NULL;

UPDATE site_settings SET content = content || jsonb_build_object('tr',
    COALESCE(content -> 'tr', '{}') || jsonb_build_object('seo', COALESCE(content #> '{tr,seo}', '{}') || jsonb_build_object('description',
    $text$Çok oyunculu oyunlar için eşleştirme, gecikme telafili odalar, oyuncu hesapları, bulut kayıtları ve gerçek zamanlı veri. Bizde barındır ya da açık kaynak olarak kendi sunucunda çalıştır. Web, Unity, Godot ve native SDK'ları var.$text$)))
WHERE content #> '{tr,seo,description}' IS NULL;
