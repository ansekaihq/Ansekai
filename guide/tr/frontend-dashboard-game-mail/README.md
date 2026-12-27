# frontend-dashboard-game-mail

## Nedir

Ansekai bir oyun backend'idir. Geliştirici, Ansekai panelinde (`Ansekai/frontend` içindeki Next.js uygulaması) bir oyun kaydeder. Bu modül **bir oyunun Mail sayfasıdır**: `/dashboard/games/<gameId>/mail` ve `/dashboard/games/<gameId>/mail/<templateId>` ekranları.

Oyun, oyuncularına kendi adresinden yazar. Geliştirici ilk ekranda e-posta hesaplarını bağlar (bir sağlayıcının SMTP sunucusu, kullanıcı adı ve parola), deneme e-postası gönderir, bugün kaç e-posta gittiğini görür, şablon listesini tutar ve kod taşıyan e-postaların rengini ve logosunu seçer. İkinci ekranda bir **şablon** parçalardan kurulur, yanında da önizlemesi durur.

Basit sözlük:

- **SMTP**: e-posta sağlayıcısının e-postaları teslim aldığı protokol. Sağlayıcı bir sunucu adı, bir port, bir kullanıcı adı ve bir parola verir.
- **Adres** ya da **hesap**: oyunun bağladığı tek bir e-posta hesabı, örneğin `no-reply@yourgame.com`.
- **Ana adres**: oyuncuların kodlarını gönderen adres (unutulan parola, e-postayı kanıtlama ve değiştirme). Hiç adres vermeyen kod da ondan gönderir.
- **Şablon**: parçalardan (başlık, metin, düğme, kod kutusu, resim, çizgi, boşluk) oluşan bir e-posta. `{player}` gibi **parametreleri** vardır, bunları oyunun kodu doldurur.
- **Kanıtlanmış e-posta**: oyuncu bir e-postadaki kodu yazmıştır, yani posta kutusu gerçekten onundur. Şablonlarla yazılan e-postalar yalnızca bu oyunculara gider.

## Sistemde nerede durur

```
tarayıcı (oyunun sahibi)
   |  sayfa yükleme                               |  fetch
   v                                              v
page.tsx, [templateId]/page.tsx  --getGame-->  main backend
   |                                              ^
   v  gameId, templateId                          |  /api/game/mail...  (next.config.ts, /api/:path* isteklerini backend'e yönlendirir)
MailAccounts, MailTemplates > MailLook, Designer -+  backend/src/game_mail/routes.cpp
```

- Onu çağıranlar: Next.js yönlendirmesi. Oyun menüsü buraya `@/lib/modules` içindeki `gameModules`'ün `mail` girdisiyle bağlanır, simgesi yan menünün `mail` simgesidir.
- Onun çağırdıkları: `@/lib/auth` içinden `getGame`, `@/lib/format` içinden `timeAgo`, ortak arayüz parçaları `ConfirmDialog`, `Segmented` ve `Select`, ve `/api/game/mail` altındaki route'lar: `GET /api/game/mail`, `POST save`, `delete`, `main`, `test`, `GET test`, `GET templates`, `GET template`, `POST template/save`, `template/delete`, `look`, `image`, `preview`.
- Onu kullanan: `kumi-area.tsx`, Send mail düğümleri için buradan `Account` ve `Listed` türlerini alır, yalnızca tür olarak.
- Sunucu tarafı [backend-game-mail](../backend-game-mail/README.md) içindedir. Kodun e-posta göndermek için yazdığı `ansekai.mail.send` ve Kumi'nin düğümü [frontend-dashboard-game-root](../frontend-dashboard-game-root/README.md) ile [frontend-kumi](../frontend-kumi/README.md) içinde anlatılır.

## Dosyalar

| dosya | ne içerir | ayrıntı |
|---|---|---|
| `page.tsx` | ilk ekranın sunucu sayfası: başlık, alt başlık, iki bileşen | [part-1.md](part-1.md#pagetsx-mailin-sunucu-sayfası) |
| `mail-accounts.tsx` | bağlı adresler: liste, bağlama ve düzenleme penceresi, deneme, ana adres | [part-1.md](part-1.md#mail-accountstsx-bağlı-adresler) |
| `words.ts` | reddedilen kayıtların ve gitmeyen e-postaların metinleri, günlük sayı için ilk tahmin | [part-1.md](part-1.md#wordsts-sunucunun-kodları-ne-demek) |
| `mail-templates.tsx` | şablon listesi ve kaç oyuncuya ulaşabilecekleri | [part-1.md](part-1.md#mail-templatestsx-şablon-listesi) |
| `mail-look.tsx` | kod taşıyan e-postaların rengi ve logosu, önizlemesiyle | [part-1.md](part-1.md#mail-looktsx-kod-taşıyan-e-postaların-görünümü) |
| `templates.ts` | şablonun türleri, parçaların ve parametrelerin adları, hata metinleri, üç başlangıç, önizlemenin kilidi | [part-1.md](part-1.md#templatests-şablon-nelerden-oluşur) |
| `picture.ts` | herhangi bir resmi base64 olarak küçük bir PNG'ye çevirir | [part-1.md](part-1.md#picturets-her-resimden-küçük-bir-png) |
| `mail.module.css` | ilk ekranın stilleri, `own` adıyla içe aktarılır | [part-1.md](part-1.md#mailmodulecss-ilk-ekranın-stilleri) |
| `[templateId]/page.tsx` | tasarım ekranının sunucu sayfası ve geri dönüş bağlantısı | [part-2.md](part-2.md#pagetsx-tasarım-ekranının-sunucu-sayfası) |
| `[templateId]/designer.tsx` | tasarım ekranı: ad, konu, parçalar, parametreler, görünüm, önizleme, kayıt, deneme | [part-2.md](part-2.md#designertsx-tasarım-ekranı) |
| `[templateId]/designer.module.css` | tasarım ekranının stilleri | [part-2.md](part-2.md#designermodulecss-tasarım-ekranının-stilleri) |

İki ekran da ortak `../game.module.css` dosyasını (`styles` adıyla) kullanır. Klasörde test dosyası yoktur.

Kaynak klasör: [mail/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.tr.md). İngilizce: [README.md](../../en/frontend-dashboard-game-mail/README.md).

## Temel kavramlar

- **Parola tek yöne gider.** Forma yazılır ve sunucuya gönderilir, hiçbir cevapta geri gelmez. Parolası boş bırakılan bir düzenleme kayıtlı olanı korur, yeter ki sunucu, port ve kullanıcı adı aynı kalsın.
- **HTML'i sunucu yazar.** Panel parçaları ve parametreleri gönderir, dönen sonucu da hiçbir şey çalıştırmayan bir çerçevede gösterir. Önizlemeyi, e-postayı yazan kodun aynısı yapar.
- **Deneme iki istektir.** Birincisi e-postayı sıraya koyar ve bir numara verir, sayfa sonra e-posta gidene ya da reddedilene kadar bu numarayı sorar.
- **Sunucunun kodları söze çevrilir.** `saveErrors`, `templateErrors` ve `words.ts` içindeki aşamalar neyin ters gittiğini ve ne yapılacağını söyler.
- **Cevap sayfanın kendisidir.** Kayıttan, silmeden ya da ana adres değişikliğinden sonra sunucu bütün listeyi döndürür ve sayfa onu gösterir.
- **Buradaki sınırlar yalnızca kolaylık içindir.** Sunucu her alanı yeniden kontrol eder.

## Okuma sırası

1. Bu README, sonra [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) içindeki "Baştan sona nasıl çalışır".
2. `page.tsx`, `mail-accounts.tsx`, `words.ts`.
3. `templates.ts`, `mail-templates.tsx`, `mail-look.tsx`, `picture.ts`.
4. [part-2.md](part-2.md): tasarım ekranı.
5. Akışlar, hatalar ve "nasıl değiştirilir" tarifleri için ARCHITECTURE.tr.md.
