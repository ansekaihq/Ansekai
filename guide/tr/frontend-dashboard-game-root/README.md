# frontend-dashboard-game-root

## Nedir

Ansekai bir oyun backend'idir. Oyun geliştiricisi Ansekai panelini (`Ansekai/frontend` içindeki Next.js web uygulaması) açar, bir "oyun" oluşturur ve ona özellikler açar. Her özellik bir **modüldür** (Player Data, Realtime Database, Storage, Cache, Plugins, Loops, Rooms, Mail...). **Plugin**, bir istemci çağırınca sunucunun çalıştırdığı Luau betiğidir. **Loop**, sunucunun saniyede birçok kez çalıştırdığı Luau betiğidir. **Room**, oyuncuların katıldığı kısa bir maçtır. **Kumi** görsel betik aracıdır: düğümler ve teller çizersiniz, Kumi Luau'yu sizin yerinize yazar. **Main** merkezi sunucudur; **node** bir bölgedeki oyun sunucusudur.

Bu modül, **`frontend/src/app/dashboard/games/[gameId]` klasörünün en üst seviyesidir**. Tek bir modülün sayfası değildir. Tüm modül sayfalarının ortak kullandığı şeylerdir:

- sayfa çerçevesi (`layout.tsx`, `game-menu.tsx`), ana sayfa (`page.tsx`) ve "oyun kilitli" durumu (`keep-open.tsx`, `delete-game.tsx`);
- ana sayfa panelleri: `usage-panel.tsx` (şimdi, fatura, bulut kayıtları) ve `activity-panel.tsx` (grafikler);
- her modülde bulunan çark penceresi: `module-settings.tsx`, içinde `exclusive-switch.tsx` ve `module-limits.tsx`;
- veri modüllerinin kullandığı düzenleyiciler: `access-rules.tsx` ve `value-editor.tsx`;
- plugin, loop ve room'ların kullandığı betik düzenleyicisi: `script-area.tsx` (anahtar), `code-area.tsx` (metin), `completions.ts` (öneriler), `kumi-area.tsx` (düğümler).

Aynı klasörde iki CSS dosyası vardır: `game.module.css` (kabuk, menü içeriği, kartlar, pencereler, anahtarlar, kurallar, ölçer, grafikler) ve `kumi.module.css` (Kumi tuvali, palet, düğümler, pinler, yan panel). Bölüm dosyasında girişleri yoktur; klasörün kendi test dosyası yoktur.

## Nerede durur

```
Next.js yönlendirme --> layout.tsx / page.tsx (sunucu) --> getGame (@/lib/auth)
alt klasörler (data, realtime, plugins, loops, rooms, mail, stats, settings, ...) --> buradaki ortak bileşenleri kullanır
istemci bileşenleri --fetch--> /api/game/* , /api/games/keep  (Next.js /api/:path* yolunu backend'e yönlendirir)
                                   |
                                   v
                            main backend (usage, metrics, games route'ları)
```

- Çağıranlar: `layout.tsx` ve `page.tsx` için Next.js yönlendirmesi; geri kalan her şey için modül alt klasörleri (örneğin `data/data-settings.tsx` ve `realtime/realtime-settings.tsx` `AccessRules` kullanır; `data/data-browser.tsx` ve `realtime/realtime-browser.tsx` `ValueEditor` kullanır; plugin, loop ve room düzenleyicileri `ScriptArea` kullanır; her modülün ayar dosyası `ModuleSettings` kullanır; `stats/page.tsx` `ActivityPanel` kullanır; `settings/page.tsx` `DeleteGame` kullanır).
- Çağırdıkları: `getGame` (`@/lib/auth`), `getSite` (`@/lib/site`), `dictionaries` (`@/lib/i18n`), `gameModules` ve `moduleGroups` (`@/lib/modules`), `@/lib/kumi/*` (graf tipleri, compile, import, layout), `@/components/*` ve `/api/game/module`, `limits`, `usage`, `metrics`, `delete`, `/api/games/keep` ile Send mail düğümleri için `mail` ve `mail/templates` route'ları.
- C++ motoruyla doğrudan konuşmaz.

## Dosyalar

| dosya | ne içerir | ayrıntı |
|---|---|---|
| `access-rules.tsx` | varsayılan erişim ve isim başına kurallar formu (Player Data anahtarları, Realtime yolları) | [part-1.md#access-rulestsx--varsayılan-erişim-artı-isim-başına-kurallar-düzenleyicisi](part-1.md#access-rulestsx--varsayılan-erişim-artı-isim-başına-kurallar-düzenleyicisi) |
| `activity-panel.tsx` | oyuncu etkinliğinin beş sayı kutusu ve yedi grafiği, 60 sn'de bir yoklanır | [part-1.md#activity-paneltsx--oyuncuların-yaptıklarının-grafikleri](part-1.md#activity-paneltsx--oyuncuların-yaptıklarının-grafikleri) |
| `code-area.tsx` | Luau için CodeMirror 6 metin düzenleyicisi, Ctrl/Cmd+S kaydeder | [part-1.md#code-areatsx--luau-için-codemirror-metin-düzenleyicisi](part-1.md#code-areatsx--luau-için-codemirror-metin-düzenleyicisi) |
| `completions.ts` | Luau sandbox'ının elle yazılmış otomatik tamamlama listeleri (React yok) | [part-1.md#completionsts--yazarken-düzenleyicinin-önerdikleri](part-1.md#completionsts--yazarken-düzenleyicinin-önerdikleri) |
| `delete-game.tsx` | oyunu adını yazarak silmek için tehlike kutusu ve onay penceresi | [part-1.md#delete-gametsx--delete-this-game-kutusu](part-1.md#delete-gametsx--delete-this-game-kutusu) |
| `exclusive-switch.tsx` | "Only this connection" kilidi, hemen veya 1-30 gün sonra | [part-1.md#exclusive-switchtsx--bir-modül-için-only-this-connection-kilidi](part-1.md#exclusive-switchtsx--bir-modül-için-only-this-connection-kilidi) |
| `game-menu.tsx` | `lib/modules`'ten kurulan yan menü | [part-1.md#game-menutsx--bir-oyunun-yan-menüsü](part-1.md#game-menutsx--bir-oyunun-yan-menüsü) |
| `keep-open.tsx` | kilitli oyunlardan hangisinin açık kalacağını seçen düğme | [part-1.md#keep-opentsx--açık-kalacak-oyunu-seçme](part-1.md#keep-opentsx--açık-kalacak-oyunu-seçme) |
| `kumi-area.tsx` | React Flow üstünde Kumi düğüm düzenleyicisi: palet, tuval, değişkenler, sorunlar, Luau önizleme | [part-1.md#kumi-areatsx--kumi-görsel-düğüm-düzenleyicisi](part-1.md#kumi-areatsx--kumi-görsel-düğüm-düzenleyicisi) |
| `layout.tsx` | sunucu çerçevesi: menü ve içerik, kilitli oyun uyarısı ve kapalı fieldset | [part-1.md#layouttsx--bir-oyunun-altındaki-her-sayfanın-çerçevesi](part-1.md#layouttsx--bir-oyunun-altındaki-her-sayfanın-çerçevesi) |
| `module-limits.tsx` | hız sınırı kuralları ve IP izin/engel listeleri | [part-1.md#module-limitstsx--hız-sınırı-ve-ip-erişim-listeleri](part-1.md#module-limitstsx--hız-sınırı-ve-ip-erişim-listeleri) |
| `module-settings.tsx` | her modülün kullandığı çark düğmesi ve ayar penceresi | [part-1.md#module-settingstsx--bir-modülün-çark-düğmesi-ve-ayar-penceresi](part-1.md#module-settingstsx--bir-modülün-çark-düğmesi-ve-ayar-penceresi) |
| `page.tsx` | oyunun ana sayfası (ad, bölge, kullanım paneli) | [part-1.md#pagetsx--bir-oyunun-ana-sayfası](part-1.md#pagetsx--bir-oyunun-ana-sayfası) |
| `script-area.tsx` | bir betiğin etrafındaki Code / Kumi anahtarı | [part-1.md#script-areatsx--bir-betiğin-etrafındaki-code--kumi-anahtarı](part-1.md#script-areatsx--bir-betiğin-etrafındaki-code--kumi-anahtarı) |
| `usage-panel.tsx` | canlı CPU/bellek/tick hızı, fatura tahmini, bulut kayıt ölçeri, 2 sn'de bir yoklanır | [part-1.md#usage-paneltsx--bir-oyunun-ana-sayfası-şimdi-fatura-bulut-kayıtları](part-1.md#usage-paneltsx--bir-oyunun-ana-sayfası-şimdi-fatura-bulut-kayıtları) |
| `value-editor.tsx` | tek bir JSON değerini sürüm kontrolüyle oluşturan, düzenleyen, silen modal | [part-1.md#value-editortsx--tek-bir-json-değerini-oluşturmak-düzenlemek-veya-silmek-için-modal](part-1.md#value-editortsx--tek-bir-json-değerini-oluşturmak-düzenlemek-veya-silmek-için-modal) |

CSS: `game.module.css` ve `kumi.module.css`, yukarıda anlatıldığı gibi.

Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/ARCHITECTURE.tr.md). İngilizce: [README.md](../../en/frontend-dashboard-game-root/README.md).

## Temel kavramlar

- Sunucu bileşeni ve istemci bileşeni: `"use client"` dosyaları tarayıcıda çalışır; `layout.tsx` ve `page.tsx` sunucuda çalışır ve düz prop geçirir.
- Kilitli oyun: planın oyun sınırını aşan oyun açılır, ama `layout.tsx` sayfayı `<fieldset disabled>` içine alır; yalnızca açık tutmak veya silmek çalışır.
- Zincirli iyimser kayıt: `ModuleSettings` değişikliği hemen gösterir, kayıtları birbiri ardına gönderir, hatada geri alır ve sayfayı yalnızca pencere kapanınca yeniler.
- Yalnızca ilk prop'lardan durum: birkaç düzenleyici prop'larını bir kez kopyalar; başka bir şeyi düzenlemek için `key` ile yeniden bağlayın (remount).
- Sürüm kontrolü: `ValueEditor` okuduğu sürümle yazar; sürüm 0 "yalnızca oluştur" demektir.
- Elle yazılmış kopya: `completions.ts`, Luau sandbox'ını elle yansıtır.
- Yoklama (polling): kullanım 2 sn'de bir, etkinlik 60 sn'de bir.

## Okuma sırası

1. Bu README, sonra part-1 içinde [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
2. `layout.tsx`, `page.tsx`, `game-menu.tsx`, `keep-open.tsx`, `delete-game.tsx`.
3. `usage-panel.tsx` ve `activity-panel.tsx`.
4. `module-settings.tsx`, sonra `exclusive-switch.tsx`, `module-limits.tsx`.
5. `access-rules.tsx`, `value-editor.tsx`.
6. `script-area.tsx`, `code-area.tsx`, `completions.ts`, sonra `kumi-area.tsx`.
7. Akışlar, hatalar ve "nasıl değiştirilir" tarifleri için ARCHITECTURE.tr.md.
