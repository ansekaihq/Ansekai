# frontend-dashboard-game-realtime: modül dizini

## Bu modül nedir
Ansekai, oyunlar için bir backend'dir. Panel, onun Next.js web arayüzüdür; oyun sahibi burada bir oyunu yönetir. Bu modül panelin tek bir sayfasıdır: `/dashboard/games/[gameId]/realtime`. Sayfa **Realtime Database** içindir. Bu veritabanı, oyunun bütün oyuncularının paylaştığı bir değer ağacıdır. Bir değer değişince onu dinleyen her istemci anında duyar.

Sahibi bu sayfada klasör açar, değer okur, düzenler, yeni değer ekler, siler ve yollar için erişim kuralları koyar. Sadece üç küçük dosya var. İçlerinde oyun mantığı yok.

## Sistemde nerede durur
```
sahibin tarayıcısı
   |  /dashboard/games/<id>/realtime açar
   v
page.tsx (sunucu) --getGame--> @/lib/auth
   |-- RealtimeSettings (istemci) --> ModuleSettings, AccessRules  (../module-settings, ../access-rules)
   |                                   POST /api/game/realtime/rules
   '-- RealtimeBrowser (istemci) --> ValueEditor, ConfirmDialog
                                       GET  /api/game/realtime
                                       POST /api/game/realtime/set | delete | delete-tree
                                              |
                                              v
                              C++ backend: backend/src/realtime/routes.cpp
```
- Kim çağırır: Next.js yönlendirmesi, sahibi sayfayı açınca. Bu dosyaları başka kimse import etmez.
- Ne çağırır: `getGame` (sunucu tarafı), `../` içindeki ortak bileşenler (`ModuleSettings`, `AccessRules`, `value-editor`), `ConfirmDialog` ve `/api/game/realtime...` route'ları. Bu route'lar frontend'de değil. C++ backend'de `Ansekai/backend/src/realtime/routes.cpp` içinde kayıtlıdır.

## Dosyalar
| dosya | ne tutar | nerede okunur |
|---|---|---|
| `page.tsx` | Sunucu sayfası: oyunu yükler, yoksa yönlendirir, başlık, ayar düğmesi ve tarayıcıyı çizer | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimepagetsx--oyunu-yükleyen-ve-tarayıcıyı-gösteren-sunucu-sayfası) |
| `realtime-settings.tsx` | Ek "Paths" erişim kuralları sekmeli ayar düğmesi | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimerealtime-settingstsx--ek-paths-sekmeli-ayar-düğmesi) |
| `realtime-browser.tsx` | Ağaç görünümü: seviye yükleme, yoklama, hepsini aç, yola git, satır içi düzenleme, silme | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgamesgameidrealtimerealtime-browsertsx--bütün-değerlerin-ağaç-görünümü) |

part-1.md içinde ayrıca: [baştan sona akış](part-1.md#baştan-sona-nasıl-çalışır), [ayarlar ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [dikkat edilecek yerler](part-1.md#dikkat-edilecek-yerler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

Mimari (akışlar, durum, hatalar, testler, tarifler): [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/realtime/ARCHITECTURE.tr.md).

## Temel kavramlar
- **path (yol)**: `config/version` gibi bölü ile ayrılmış ad.
- **node**: bir yolda duran değer; `version` (iki kişi aynı anda düzenlerse anlamak için) ve `access` seviyesi vardır.
- **klasör**: altında değer olan yol. Kök seviyenin yolu `""`.
- **seviye (level)**: bir klasörün doğrudan çocuklarının listesi. Sadece açılan seviyeler yüklenir.
- **erişim seviyeleri**: `public`, `players`, `shared`, `server`. Bir kural yolunun altındaki her şeyi kapsar, en yakın kural kazanır. Panel her zaman yazabilir.
- **yoklama (polling)**: ağaç 10 saniyede bir yeniden yüklenir. Panel canlı abone olmaz.
- **sürüm çakışması**: eski `version` ile kayıt reddedilir. Kullanıcı Esc'ye basıp yeniden dener.

## Yeni biri için okuma sırası
1. [part-1.md](part-1.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `page.tsx` (kısa).
3. `realtime-settings.tsx` (kısa).
4. `realtime-browser.tsx`: önce tipler ve sabitler, sonra `refresh`, `toggle`, `saveInline`, `remove`, `renderLevel`.
5. "Dikkat edilecek yerler", sonra [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/realtime/ARCHITECTURE.tr.md).
