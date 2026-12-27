# frontend-dashboard-game-auth

## Nedir

Ansekai bir oyun backend'idir. Geliştirici, Ansekai panelinde (`Ansekai/frontend` içindeki Next.js uygulaması) bir oyun kaydeder. Her oyunun modülleri vardır (auth, data, rooms...). Bu modül, **bir oyunun Auth sayfasıdır**: `/dashboard/games/<gameId>/auth` (Methods) ve `/dashboard/games/<gameId>/auth/users` (Users) ekranları.

Geliştirici burada oyuncuların nasıl giriş yapacağını (e-posta ve parola, Google, misafir), hangi Google OAuth istemci kimliklerinin kabul edileceğini, boştaki misafirlerin ne zaman silineceğini, girişten sonra oyuncunun hangi token'ı tutacağını seçer. Oyunculara bakar ve yönetici işlemleri yapar (kimliği kopyala, parolayı sıfırla, e-postayı değiştir, oturumları sıfırla, sil).

Basit sözlük: **main** = paneli ve yönetim API'sini sunan merkezi Ansekai sunucusu. **Modül** = bir oyunun kendi ayarları olan özellik alanı. **Misafir** = e-postası olmayan oyuncu. **Oturum** = giriş yapmış tek bir cihaz. **Token** = oyuncunun kim olduğunu kanıtlamak için sakladığı şey.

## Sistemde nerede durur

```
tarayıcı (geliştirici)
   |  sayfa yükleme                   |  düğme tıklamaları / fetch
   v                                  v
Next.js sunucu bileşenleri --getGame--> main backend
(layout.tsx, page.tsx, users/page.tsx)  (backend/src/games/routes.cpp)
   ^                                  ^
   | router.refresh()                 | /api/game/...  (next.config.ts, /api/:path* isteklerini backendUrl'ye yönlendirir)
istemci bileşenleri (kartlar, liste) -+
```

- Onu çağıranlar: Next.js yönlendirmesi `layout.tsx`, `page.tsx`, `users/page.tsx` dosyalarını çağırır. Ortak `ModuleSettings` (`../module-settings`) `auth-settings.tsx` tarafından çağrılır.
- Onun çağırdıkları: `@/lib/auth` içinden `getGame`, `@/lib/modules` ve `@/lib/format` yardımcıları ve backend'in on `/api/game/...` rotası: `auth-method`, `google-clients`, `guest-cleanup`, `idle-guests`, `tokens`, `players`, `player/delete`, `player/reset-sessions`, `player/reset-password`, `player/email`.
- C++ motoruyla doğrudan konuşmaz.

## Dosyalar

| dosya | ne içerir | ayrıntı |
|---|---|---|
| `auth-settings.tsx` | Auth ayar kontrolü, Tokens sekmesini ekler | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-settingstsx--auth-modülünün-ayar-kontrolü-bir-tokens-sekmesiyle](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-settingstsx--auth-modülünün-ayar-kontrolü-bir-tokens-sekmesiyle) |
| `auth-tabs.tsx` | Methods / Users alt gezinmesi | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-tabstsx--methods--users-alt-gezinmesi](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthauth-tabstsx--methods--users-alt-gezinmesi) |
| `google-clients.tsx` | kabul edilen Google OAuth istemci kimlikleri (en fazla 10) | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthgoogle-clientstsx--kabul-edilen-google-oauth-istemci-kimliklerinin-listesi](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthgoogle-clientstsx--kabul-edilen-google-oauth-istemci-kimliklerinin-listesi) |
| `guest-cleanup.tsx` | boştaki misafir temizliği: anahtar, gün sayısı, önizleme | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthguest-cleanuptsx--boştaki-misafirlerin-otomatik-silinmesi](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthguest-cleanuptsx--boştaki-misafirlerin-otomatik-silinmesi) |
| `layout.tsx` | ortak çerçeve: başlık, ayarlar, alt başlık, sekmeler | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthlayouttsx--iki-auth-sayfasının-ortak-çerçevesi](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthlayouttsx--iki-auth-sayfasının-ortak-çerçevesi) |
| `page.tsx` | Methods sayfası: hangi kartların görüneceğini seçer | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthpagetsx--methods-sayfası](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthpagetsx--methods-sayfası) |
| `sign-in-methods.tsx` | giriş yöntemlerini açıp kapatma | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthsign-in-methodstsx--giriş-yöntemlerini-açıp-kapatma](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthsign-in-methodstsx--giriş-yöntemlerini-açıp-kapatma) |
| `token-settings.tsx` | token türü ve ömrü | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthtoken-settingstsx--token-türü-ve-ömrü](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthtoken-settingstsx--token-türü-ve-ömrü) |
| `users/page.tsx` | Users sayfası sarmalayıcısı | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthuserspagetsx--users-sayfası](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthuserspagetsx--users-sayfası) |
| `users/user-actions.tsx` | satır menüsü, onay diyalogları, parola üretici | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-actionstsx--satır-menüsü-ve-onay-diyalogları](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-actionstsx--satır-menüsü-ve-onay-diyalogları) |
| `users/user-list.tsx` | aranabilir sayfalı oyuncu listesi, istatistikler | [part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-listtsx--aranabilir-sayfalı-oyuncu-listesi](part-1.md#ansekaifrontendsrcappdashboardgamesgameidauthusersuser-listtsx--aranabilir-sayfalı-oyuncu-listesi) |

Klasörde başka dosya yok (CSS dosyası yok; stiller `../game.module.css` içinden gelir). Klasörde test dosyası yoktur.

Kaynak klasör: [auth/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/auth/). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/auth/ARCHITECTURE.tr.md). İngilizce: [README.md](../../en/frontend-dashboard-game-auth/README.md).

## Temel kavramlar

- Sunucu bileşeni ve istemci bileşeni: `"use client"` olan dosyalar durumu tarayıcıda tutar; diğerleri veriyi sunucuda okur ve düz prop geçirir.
- `router.refresh()`: kayıttan sonra kart, Next.js'ten sunucu bileşenlerini yeniden okumasını ister.
- Listeyi bütünüyle değiştirme: Google istemcileri her seferinde tam liste olarak gönderilir.
- Email verified: oyuncu, oyunun gönderdiği e-postadaki kodla adresini kanıtlamıştır. Kodlar için [ayarların Mail sekmesinde](../frontend-dashboard-game-settings/part-2.md) bir adres gerekir. Bu e-postaların görünümü [Mail sayfasında](../frontend-dashboard-game-mail/README.md) tasarlanır.
- İki adımlı silme: Remove, sonra onayla ya da Keep.
- Debounce: misafir önizlemesi 300 ms, kullanıcı araması 250 ms bekler.
- Ön yüz sınırları yalnızca kolaylıktır; backend zorlamalıdır.

## Okuma sırası

1. Bu README, sonra [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) içindeki "Baştan sona nasıl çalışır".
2. `layout.tsx`, `page.tsx`, `auth-tabs.tsx`.
3. `sign-in-methods.tsx`, sonra `google-clients.tsx`, `guest-cleanup.tsx`, `token-settings.tsx`.
4. `users/user-list.tsx`, sonra `users/user-actions.tsx`.
5. Akışlar, hatalar ve "nasıl değiştirilir" tarifleri için ARCHITECTURE.tr.md.
