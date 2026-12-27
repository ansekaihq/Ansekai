# frontend-dashboard-game-plugins

## Bu modül nedir

Ansekai bir oyun backend'idir (sunucu tarafı). Oyun geliştiricisi, Ansekai panelinde (Next.js ve React ile yazılmış web paneli) bir "oyun"un sahibidir. **Plugin**, oyuncunun cihazında değil Ansekai sunucusunda çalışan bir Luau kod parçasıdır (Luau küçük ve güvenli bir betik dilidir). Oyuncu onu değiştiremez.

Bu modül **plugin'lerin ön yüzüdür**: `/dashboard/games/<gameId>/plugins` altındaki iki panel ekranı.

- **Liste ekranı** oyunun her plugin'ini kart olarak, dört sayıyı (canlı plugin, çalıştırma, hata, ortalama süre), bir log konsolunu ve "New plugin" penceresini gösterir.
- **Editör ekranı** (`.../plugins/<pluginId>`) bir kod editörü (ya da Kumi görsel graf editörü; Kumi = Ansekai'nin Luau'ya derlenen görsel betik sistemi), "Try it" test kutusu, plugin'in sunduklarının listesi, kendi bağlantı ayarları, sürüm geçmişi ve kapat / sil düğmelerini içerir.

Kod [`frontend/src/app/dashboard/games/[gameId]/plugins`](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/) klasöründedir. 6 kaynak dosya vardır, kendi CSS dosyası yoktur.

## Sistemde nerede durur

```
tarayıcı (oyun geliştiricisi)
   |  /dashboard/games/G/plugins[/P] açılır
   v
bu modül (Next.js sayfaları + React client bileşenleri)
   |  fetch /api/game/...   (next.config.ts rewrite'ı /api/* isteklerini backend'e iletir)
   v
backend (C++ sunucu; backend/src/plugins/routes.cpp bu route'lardan söz eder)
```

- **Kim çağırır:** Next.js, URL ile. Frontend'de bu dosyaları başka hiçbir şey import etmez (grep ile bakıldı).
- **Ne çağırır:** `@/lib/auth` içinden `getGame` (sunucuda), komşu klasörlerdeki `ModuleSettings` ve `ScriptArea`, `pluginStarter`, `readGraph`, `toneOf` yardımcıları ve HTTP route'ları. Veritabanına ya da dosyaya hiç dokunmaz.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
| --- | --- | --- |
| `plugins/page.tsx` | Listenin sunucu sayfası: oyunu yükler, yoksa yönlendirir, başlık, ayar dişlisi ve listeyi çizer | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspagetsx--listenin-sunucu-sayfası) |
| `plugins/plugin-settings.tsx` | Tüm Plugins modülünün ayarı için `ModuleSettings` etrafında ince client sarmalayıcı | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginsplugin-settingstsx--modül-ayarlarının-etrafındaki-ince-client-sarmalayıcısı) |
| `plugins/plugin-list.tsx` | Kartlar, istatistik, loglar, 10 sn'de bir yenileme, "New plugin" penceresi (`PluginList`, `stateOf`, `kinds`, `refreshMs`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginsplugin-listtsx--liste-istatistikler-loglar-ve-new-plugin-penceresi) |
| `plugins/[pluginId]/page.tsx` | Editörün sunucu sayfası; `key={pluginId}` durumu sıfırlar | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidpagetsx--editörün-sunucu-sayfası) |
| `plugins/[pluginId]/plugin-editor.tsx` | Tüm editör: kaydet, yayınla, geri al, aç/kapat, sil, test (`PluginEditor`, `every`, `nameOfError`, `outcomes`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidplugin-editortsx--editör-ekranının-tamamı) |
| `plugins/[pluginId]/own-settings.tsx` | Plugin'in kendi bağlantı ayarlarının anahtarı ve ayarları (`OwnSettings`) | [part-1](part-1.md#ansekaifrontendsrcappdashboardgamesgameidpluginspluginidown-settingstsx--own-settings-kartı) |

Bölümün diğer kısımları: [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Taslak / canlı / kapalı:** editördeki metin taslaktır. "Publish" istemcilerin çalıştırdığı numaralı bir sürüm üretir. `liveVersion === null` = "Draft"; yayınlı ama kapalı = "Off"; yayınlı ve açık = "Live vN".
- **İşleyici türleri:** `rpc` ("call" görünür, oyunun adıyla çağırdığı fonksiyon), `hook` ("event", bir şey olunca çalışır: `player.registered`, `player.signed_in` ya da `player.verified`), `job` ("timer", her N saniyede çalışır).
- **Own settings:** plugin, kendi kopyasını açmazsan Plugins modülünün ayarlarını izler (modül adı `plugin:<pluginId>`).
- **Test çalıştırma:** "Try it" editördeki metni sunucuya yollar; sunucu çalıştırır, arayüz hiçbir şeyin kaydedilmediğini söyler. Kodun test çalıştırmasında gönderdiği e-posta da yola çıkmaz.
- **Yenileme:** liste her 10 saniyede bir yeniden yüklenir.

## Yeni gelen için okuma sırası

1. [part-1: Bu bölüm nedir](part-1.md#bu-bölüm-nedir) ve [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
2. `page.tsx` ve `plugin-settings.tsx` (kısa).
3. `plugin-list.tsx`.
4. `[pluginId]/page.tsx`, sonra `plugin-editor.tsx`, sonra `own-settings.tsx`.
5. [Tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), sonra [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/plugins/ARCHITECTURE.tr.md).
