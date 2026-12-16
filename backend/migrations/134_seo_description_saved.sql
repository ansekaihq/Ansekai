-- The landing editor saved every field with the content, so the old default description stayed as if the admin wrote it and 130 left it
-- Only a description that is the old default word for word changes, one the admin wrote stays
UPDATE site_settings SET content = jsonb_set(content, '{en,seo,description}', to_jsonb($text$Matchmaking, lag-compensated rooms, player accounts, cloud saves and realtime data for multiplayer games. Hosted, or open source on your own servers. SDKs for Web, Unity, Godot and native.$text$::text))
WHERE content #>> '{en,seo,description}' = $text$Matchmaking, rooms with lag compensation, player accounts, cloud saves and realtime data for multiplayer games. Open source and on servers you run, with one SDK for the browser and Luau on the server.$text$;

UPDATE site_settings SET content = jsonb_set(content, '{tr,seo,description}', to_jsonb($text$Çok oyunculu oyunlar için eşleştirme, gecikme telafili odalar, oyuncu hesapları, bulut kayıtları ve gerçek zamanlı veri. Bizde barındır ya da açık kaynak olarak kendi sunucunda çalıştır. Web, Unity, Godot ve native SDK'ları var.$text$::text))
WHERE content #>> '{tr,seo,description}' = $text$Çok oyunculu oyunlar için eşleştirme, gecikme telafili odalar, oyuncu hesapları, bulut kayıtları ve gerçek zamanlı veri. Açık kaynak ve kendi sunucularında; tarayıcı için tek SDK, sunucuda Luau.$text$;
