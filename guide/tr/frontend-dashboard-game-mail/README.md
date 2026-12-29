# frontend-dashboard-game-mail

## Nedir

Ansekai bir oyun backend'idir. Geliştirici, Ansekai panelinde (`Ansekai/frontend` içindeki Next.js uygulaması) bir oyun kaydeder. Bu modül **bir oyunun Mail sayfasıdır**: `/dashboard/games/<gameId>/mail` ve `/dashboard/games/<gameId>/mail/<templateId>` ekranları.

Oyun, oyuncularına kendi bir adresinden ya da Ansekai'den aldığı bir adresten yazar. Geliştirici ilk ekranda oyunun e-postalarını küçük resimler olarak görür: kodun gönderdiği şablonlar ve kendiliğinden giden, kod taşıyan e-postalar. İkinci ekran **düzenleyicidir**: e-posta orada kurulur, metinler durdukları yere yazılır, oyunun ihtiyaç duyduğu kadar dilde.

E-postaların çıktığı adresler ayarların Mail sekmesindedir, [frontend-dashboard-game-settings](../frontend-dashboard-game-settings/part-2.md) sayfasına bakın.

Basit sözlük:

- **Şablon**: parçalardan (başlık, metin, düğme, kod kutusu, resim, QR kodu, çizgi, boşluk) oluşan bir e-posta. `{player}` gibi **parametreleri** vardır, bunları oyunun kodu doldurur.
- **Satır**: e-postanın parçaları satırlar halinde durur, bir satırda yan yana en fazla üç parça olur.
- **QR kodu**: telefon kamerasının okuduğu bir resim. İçinde bir bağlantı ya da harf ve rakamlardan oluşan bir kod vardır. İçine bir parametre konunca her oyuncu kendi QR kodunu alır.
- **Bileşenler (components)**: tek bir parçaya ait ayarlar: metni, kutusu, bağlantısı, yeri. Söz, oyun motorlarından gelir.
- **İlk dil**: şablonun bütün metinleri yazılmış olan dili. Diğer dillerde eksik metin olabilir.
- **Kod taşıyan e-posta**: unutulan parola, e-postayı kanıtlama ve yeni e-posta için giden e-posta. Metinleri sunucunun, görünümü oyunundur.
- **Adres** ya da **hesap**: bir oyunun e-postalarının çıktığı yer. Bağlanmış bir e-posta hesabıdır, örneğin `no-reply@yourgame.com`, ya da oyunun Ansekai'den aldığı bir addır, örneğin `yourgame@ansekai.games`. Kodları **ana** adres gönderir.
- **Testçi**: bu geliştiricinin deneme e-postalarına evet demiş kişi. Ansekai'den alınan bir adresten deneme başka kimseye gitmez.
- **Kanıtlanmış e-posta**: oyuncu bir e-postadaki kodu yazmıştır, yani posta kutusu gerçekten onundur. Şablonlarla yazılan e-postalar yalnızca bu oyunculara gider.

## Sistemde nerede durur

```
tarayıcı (oyunun sahibi)
   |  sayfa yükleme                               |  fetch
   v                                              v
page.tsx, [templateId]/page.tsx  --getGame-->  main backend
   |                                              ^
   v  gameId, templateId                          |  /api/game/mail...  (next.config.ts, /api/:path* isteklerini backend'e yönlendirir)
MailTemplates, OpenEditor > Editor ---------------+  backend/src/game_mail/routes.cpp
```

- Onu çağıranlar: Next.js yönlendirmesi. Oyun menüsü buraya `@/lib/modules` içindeki `gameModules`'ün `mail` girdisiyle bağlanır, simgesi yan menünün `mail` simgesidir.
- Onun çağırdıkları: `@/lib/auth` içinden `getGame`, `@/lib/color` içinden `contrast` ve `lettersOn`, ortak arayüz parçaları `ConfirmDialog`, `Select` ve `ColorPicker`, paneldeki QR kodları için `uqr` kütüphanesinin `encode` fonksiyonu, ve `/api/game/mail` altındaki route'lar: `GET /api/game/mail`, `GET templates`, `GET template`, `POST template/save`, `template/delete`, `codes/save`, `GET image`, `POST image`, `preview`, `test`, `GET test`. Testçiler için, ayarlardaki `askReady` üzerinden `GET /api/mail/ready`.
- Onu kullananlar: `../settings/mail-accounts.tsx` ve `ready-address.tsx`, sunucunun söylediklerinin metinlerini `words.ts`'ten alır. `../kumi-area.tsx`, Send mail düğümleri için `templates.ts`'ten `Listed` türünü ve `languageName`'i alır. Ters yönde bu klasör de `../settings/mail-accounts`'tan `Account` türünü, `../settings/ready`'den `askReady`'yi ve `../settings/pick-tester`'dan `PickTester`'ı alır.
- Sunucu tarafı [backend-game-mail](../backend-game-mail/README.md) içindedir. Kodun e-posta göndermek için yazdığı `ansekai.mail.send` ve Kumi'nin düğümü [frontend-dashboard-game-root](../frontend-dashboard-game-root/README.md) ile [frontend-kumi](../frontend-kumi/README.md) içinde anlatılır.

## Dosyalar

| dosya | ne içerir | ayrıntı |
|---|---|---|
| `page.tsx` | ilk ekranın sunucu sayfası: başlık, alt başlık, liste | [part-1.md](part-1.md#pagetsx-mailin-sunucu-sayfası) |
| `mail-templates.tsx` | kartlar halinde şablonlar ve kod taşıyan e-postalar, ve neden hiçbir e-postanın gitmediğini söyleyen not | [part-1.md](part-1.md#mail-templatestsx-şablonlar-ve-kod-taşıyan-e-postalar) |
| `mail-view.tsx` | panelde bir e-posta çizer, listede küçük, düzenleyicide bütün | [part-1.md](part-1.md#mail-viewtsx-panelde-çizilen-e-posta) |
| `fonts.ts` | adlarıyla bir e-postanın yazı tipleri | [part-1.md](part-1.md#fontsts-bir-e-postanın-yazı-tipleri) |
| `qr-picture.tsx` | panelde bir QR kodu çizer; şekilleri, renkleri ve logosuyla | [part-1.md](part-1.md#qr-picturetsx-panelde-çizilen-qr-kodu) |
| `templates.ts` | bir e-postanın türleri, parçanın ilk görünümü, diller, hata metinleri, üç başlangıç, önizlemenin kilidi | [part-1.md](part-1.md#templatests-bir-e-posta-nelerden-oluşur) |
| `words.ts` | reddedilen kayıtların, başlamayan denemelerin ve gitmeyen e-postaların metinleri, günlük sayı için ilk tahmin | [part-1.md](part-1.md#wordsts-sunucunun-kodları-ne-demek) |
| `picture.ts` | herhangi bir resmi base64 olarak küçük bir PNG'ye çevirir | [part-1.md](part-1.md#picturets-her-resimden-küçük-bir-png) |
| `mail.module.css`, `mail-view.module.css` | ilk ekranın ve çizilen e-postanın stilleri | [part-1.md](part-1.md#mailmodulecss-ve-mail-viewmodulecss-stiller) |
| `[templateId]/page.tsx` | düzenleyicinin sunucu sayfası | [part-2.md](part-2.md#pagetsx-düzenleyicinin-sunucu-sayfası) |
| `[templateId]/open-editor.tsx` | düzenleyicinin ihtiyaç duyduklarını getirir, yeni şablona başlangıç seçtirir | [part-2.md](part-2.md#open-editortsx-düzenleyiciden-önce-gelen) |
| `[templateId]/draft.ts` | taslak, onu değiştiren her şey ve geri adımları | [part-2.md](part-2.md#draftts-taslak-ve-onu-değiştirenler) |
| `[templateId]/editor.tsx` | düzenleyici: üst çubuk, e-posta, tuşlar, kayıt, deneme, çıkış | [part-2.md](part-2.md#editortsx-düzenleyici) |
| `[templateId]/mail-text.tsx` | e-postanın içinde yazılan metin, parametreleri tek parça olarak | [part-2.md](part-2.md#mail-texttsx-e-postanın-içinde-yazılan-metin) |
| `[templateId]/use-carry.ts` | bir parçayı yerine sürüklemek | [part-2.md](part-2.md#use-carryts-parça-sürüklemek) |
| `[templateId]/inspector.tsx` | seçili parçanın bileşenleri | [part-2.md](part-2.md#inspectortsx-parçanın-bileşenleri) |
| `[templateId]/drawers.tsx` | katmanlar, parametreler ve şablonun ayarları | [part-2.md](part-2.md#drawerstsx-katmanlar-parametreler-ve-ayarlar) |
| `[templateId]/icons.tsx` | düzenleyicinin simgeleri | [part-2.md](part-2.md#iconstsx-simgeler) |
| `[templateId]/editor.module.css` | düzenleyicinin stilleri | [part-2.md](part-2.md#editormodulecss-düzenleyicinin-stilleri) |

İlk ekran ortak `../game.module.css` dosyasını da (`styles` adıyla) kullanır. Klasörde test dosyası yoktur.

Kaynak klasör: [mail/](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/mail/ARCHITECTURE.tr.md). İngilizce: [README.md](../../en/frontend-dashboard-game-mail/README.md).

## Temel kavramlar

- **Tek tasarım, çok dil.** Şablondaki her metin, dilden sözlere giden bir eşlemedir. Renkler, yazı tipleri, yerler, resimler ve QR kodları bütün dillerde aynıdır.
- **Eksik dile şablon karar verir.** Kod bir dil ister; o dili olmayan şablon ya ilk diliyle gider ya da hiç gitmez.
- **HTML'i sunucu yazar.** Panel parçaları ve parametreleri gönderir. Oyuncunun aldığını da düzenleyicideki gözün gösterdiğini de sunucuda aynı kod yazar. İçine yazılan e-postayı ise panel aynı sayılarla, aynı yazı tipleriyle ve aynı QR kodu şekilleriyle çizer.
- **Kod taşıyan e-postanın sözleri sabittir.** Düzenleyici onları taşır, renklendirir, onlara bir yazı tipi verir, aralarına resim, çizgi ve boşluk ekler. Onları değiştiremez, çoğaltamaz ve silemez; yanlarında QR kodu da duramaz.
- **Resim ya e-postayla gider ya da başka yerde durur.** Seçilen bir resim her e-postayla birlikte gider ve hemen görünür. URL'den gelen resmi oyuncunun e-posta uygulaması yükler. Adresi oyunun kodundan da gelebilir.
- **Taslağın adımları vardır.** Her değişiklik bir taslaktan sonrakine giden bir fonksiyondur, bu yüzden geri alma ve yineleme her şeyde çalışır, yazıda da.
- **Deneme iki istektir.** Birincisi e-postayı sıraya koyar ve bir numara verir, sayfa sonra e-posta gidene ya da reddedilene kadar bu numarayı sorar.
- **Sunucunun kodları söze çevrilir.** `templateErrors` ve `words.ts` içindeki aşamalar neyin ters gittiğini ve ne yapılacağını söyler.
- **Buradaki sınırlar yalnızca kolaylık içindir.** Sunucu her alanı yeniden kontrol eder.

## Okuma sırası

1. Bu README, sonra [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) içindeki "Baştan sona nasıl çalışır".
2. `templates.ts`: türler, geri kalan her şey onlar üzerinedir.
3. `mail-templates.tsx`, `fonts.ts` ve `qr-picture.tsx` ile birlikte `mail-view.tsx`, `words.ts`, `picture.ts`.
4. [part-2.md](part-2.md): önce `draft.ts`, sonra `editor.tsx` ve parçaları.
5. Akışlar, hatalar ve "nasıl değiştirilir" tarifleri için ARCHITECTURE.tr.md.
