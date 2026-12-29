# Mimari: panel oyun Mail sayfası

Klasör: `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`. Fonksiyon ayrıntıları: [part-1](../../../../../../../guide/tr/frontend-dashboard-game-mail/part-1.md) (e-posta listesi, bir e-postanın yapısı) ve [part-2](../../../../../../../guide/tr/frontend-dashboard-game-mail/part-2.md) (düzenleyici). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-mail/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Sözlük: **şablon** = parçalardan ve parametrelerden oluşan e-posta, kod onu adıyla gönderir. **satır** = yan yana en fazla üç parça. **bileşenler** = tek bir parçanın ayarları, düzenleyicide onun yanında durur. **ilk dil** = bütün metinleri yazılmış olan ve diğerlerinin yerine duran dil. **kod taşıyan e-posta** = unutulan parola, e-postayı kanıtlama, yeni e-posta: sözler sunucunun, görünüm oyunun. **taslak** = düzenleyicinin tuttuğu şey. **adres** = sahibin ayarlarda bağladığı e-posta hesabı ya da oyunun orada Ansekai'den aldığı bir ad (`kind`'ı `ready`'dir). **testçi** = bu geliştiricinin deneme e-postalarına evet demiş kişi. **aşama** = bir e-postanın durduğu adım.

## Nedir

Ansekai panelinde bir oyunun Mail sayfası. Oyunun sahibi oyunun bütün e-postalarını görür, çok dilli şablonlar tasarlar ve kod taşıyan e-postalara görünümlerini verir. `Ansekai/backend/src/game_mail/routes.cpp` içindeki route'ların üstünde ince bir istemcidir: her şeyi sunucu kontrol eder, saklar, HTML'i yazar ve e-postaları gönderir. E-postaların çıktığı hesaplar oyunun [ayarlarındadır](../settings/ARCHITECTURE.tr.md).

## Parçalar ve nasıl konuşurlar

```
page.tsx (sunucu) --> getGame, oyun yoksa redirect
   '-- MailTemplates (istemci) --> MailNote --> ../settings?tab=mail bağlantısı
            |-- kartlar --> mail-view.tsx (SmallMail), templates.ts (türler, metinler)
            '-- ConfirmDialog
[templateId]/page.tsx (sunucu) --> getGame, oyun yoksa redirect
   '-- OpenEditor (istemci) --> templates.ts başlangıçları, SmallMail, ../settings/ready.ts içindeki askReady
            '-- Editor --> draft.ts (useDraft ve bütün değişiklikler)
                  |-- MailText (yazma)    |-- use-carry.ts (sürükleme)
                  |-- Inspector (parçanın bileşenleri) --> ColorPicker, Select (yazı tipleri), qr-picture.tsx (şekiller), picture.ts
                  |-- Layers, Parameters, Settings (drawers.tsx)
                  |-- ../settings/pick-tester.tsx içindeki PickTester
                  '-- mail-view.tsx (PartView), templates.ts (framed), words.ts (stageText, testErrors)
mail-view.tsx --> fonts.ts (stackOf), qr-picture.tsx (QrPicture) --> uqr kütüphanesi
../settings/mail-accounts.tsx, ready-address.tsx --> words.ts ; Account türü burada kullanılır
../kumi-area.tsx --> languageName ve Listed türü
```

Sunucu bileşenleri yalnızca kimlikleri geçirir. İstemci bileşenleri `/api/game/mail...` çağırır, `frontend/next.config.ts` içindeki `rewrites()` bunu backend'e yönlendirir. Yalnızca Ansekai'den alınan bir adresten denemeyi kimin alabileceği `/api/mail/ready`'den gelir, ona main kendisi cevap verir. Home'u ağın başka bir sunucusu olan oyuna o sunucu cevap verir, çağrıyı, resimleri de, main iletir.

E-posta iki kez çizilir: tıklanacak ve içine yazılacak bir şey olarak `mail-view.tsx`, oyuncu için `backend/src/game_mail/page.cpp` tarafından. İkisi aynı sayıları kullanır. Düzenleyicinin gözü ikincisini gösterir.

İki şey daha iki tarafta da vardır. QR kodu panelde `qr-picture.tsx`'in çizdiği bir SVG, e-postada `qr_picture.cpp`'nin çizdiği bir PNG'dir. `fonts.ts` içindeki yazı tipleri `page.cpp` içindeki `fonts()` ile aynıdır, e-posta yalnızca adlarını saklar.

## Ana veri akışları

Sayfayı açma:

```
aynı anda GET templates + GET mail -> { reach, templates, codes, feet, fonts } + { accounts }
   accounts -> MailNote: adres yok | kendi hesaplarından biri durmuş | kodları gönderen yok | ana adres denenmemiş | hiçbir şey
   templates, codes -> kartlar (altı satır, ilk dil), resimler GET image'dan
```

E-posta tasarlama:

```
yazma, sürükleme, sürgüler, çekmeceler -> change(draft => draft) -> past'a bir adım -> e-posta yeniden çizilir
göz   -> 150 ms -> POST preview {language, content} ya da {language, codes, content} -> {html} -> framed(html) -> <iframe sandbox="">
Save  -> POST template/save {templateId ya da "", name, content} -> kaydedilen şablon, yeni şablonda tarayıcıdaki adres değişir
      -> kod taşıyan e-posta için POST codes/save {kinds, content}, tek tür ya da üçü birden
Send it to me -> değişen varsa kaydeder -> POST test {accountId, language, templateId ya da codes, to} -> {test: numara}
      Ansekai'den alınan bir adreste birden fazla testçi varsa düğme "Send a test" olur ve kime diye sorar
      her 700 ms GET test?test=numara -> waiting | sent | unsure | failed + aşama + üç rakam
resim, QR kodunun logosu -> pictureOf(dosya): base64 olarak küçük PNG -> POST image -> id -> part.image
URL'den resim -> part.url, içinde parametrelerle ya da tamamı tek bir parametre -> panel örneklerle, oyuncunun e-posta uygulaması değerlerle yükler
QR kodu -> part.url -> panelde bir SVG, sunucudan her oyuncu için bir PNG
```

Eksik bir dil; kod gönderirken sunucu karar verir:

```
ansekai.mail.send(player, { template, language, ... })
   dil verilmedi        -> şablonun ilk dili
   aynısı ya da yakını var -> o dil
   missing = "default"  -> ilk dil
   missing = "stop"     -> false, "no_language" ve warn açıksa kayıtlarda bir uyarı
```

## Durum nerede yaşar

- Gerçek veri: backend veritabanı (sürümleriyle şablonlar, kod taşıyan e-postaların görünümleri, resimler, sıradaki e-postalar). Tarayıcıda hiçbir şey saklanmaz.
- Tarayıcı belleği: `MailTemplates` içindeki `page` sunucunun son cevabıdır. Düzenleyicide `useDraft` taslağı en fazla 100 geri adımla tutar, `saved` sunucudaki haldir, `dirty` ikisini karşılaştırır. Çıkarılan bir dilin metinleri yalnızca taslakta kalır.
- Yazılmakta olan metin sayfanın kendisindedir (`contenteditable`), `MailText` onu her harfte taslağa yazar.
- URL: `/mail/new` kaydedilmemiş bir şablondur, ilk kayıttan sonra yolda id'si durur. `/mail/reset`, `/mail/verify` ve `/mail/change` kod taşıyan e-postalardır.

## Thread'ler ve kilitler

Tarayıcı kodu tek thread'lidir. Yeni bir önizleme başlayınca öncekini bir `AbortController` bitirir, böylece eski bir cevap yenisinin üstüne gelmez. Yükleme effect'leri sayfa gittikten sonra gelen cevapları kullanmaz. `pending`; kayıt, deneme ya da resim sürerken düğmeleri kapatır. Aynı şablonu kaydeden iki sekmede sonraki kayıt en yeni sürüm olur.

## Nasıl bozulur, nasıl toparlanır

- Oyun yoksa: iki sayfa da `/dashboard`'a yönlendirir.
- Liste ya da düzenleyici yüklenmezse (örneğin oyunun sunucusu güncellenirken, daha eski bir sunucuyu `isOfToday` fark eder): bir metin bunu söyler, sayfayı yeniden yüklemek yeterlidir.
- Daha yeni bir sunucunun kaydettiği şablon: kartı, bu sunucunun onu gösteremediğini söyler.
- `fonts` göndermeyen daha eski bir sunucu: düzenleyici yazı tipleri, QR kodları, resim adresleri ve yükseklikleri olmadan çalışır (`today` false'tur).
- URL'den gelen ve yüklenmeyen bir resim: yerinde bir simge durur.
- Reddedilen kayıt: kodun metni düzenleyicinin altında görünür, taslak olduğu gibi kalır. Reddedilen bir ad ayarları açar.
- Göz açıkken sunucunun reddettiği taslak: metni görünür, son iyi önizleme kalır.
- Kaydedilmemiş değişikliklerle çıkmak; bağlantıyla, Geri ile ya da sekmeyi kapatarak: önce sorulur.
- Başarısız deneme hangi aşamada durduğunu ve ne yapılacağını söyler. E-posta sunucusunun kendi metni panele gelmez, yalnızca üç rakamı gelir.
- Haber alınamayan deneme: düzenleyici 180 sorudan sonra hâlâ yolda olduğunu söyler.
- Ansekai'den alınan bir adresin kısa süre dinlenmesi dert değildir ve not çıkarmaz, sebebini ayarlardaki kartı söyler.
- Main testçilerin kim olduğunu söylemiyorsa deneme sahibine gider.

## Güvenlik sınırları

- Güvendiği: backend. Her route yalnızca oturum açmış oyun sahibini kabul eder, deploy anahtarı ya da bir program oraya giremez.
- Ansekai'den alınan bir adresten deneme yalnızca testçilere gider. Pencere başka kimseyi göstermez, main de başka herkesi reddeder.
- Panel e-postanın HTML'ini yazmaz ve kendi sayfasına koymaz. Sunucunun yazdığı, `sandbox=""` olan ve betiğe izin vermeyen, istek olarak da yalnızca `https` üzerinden resimlere izin veren bir Content Security Policy taşıyan çerçeveye girer.
- Birinin e-postaya yazdığı ya da yapıştırdığı her şey metin düğümü olur, asla HTML değil. Yalnızca bilinen parametre parçaları birer öğedir.
- Kod taşıyan e-postaların sözleri sunucunundur. Bunlardan biri eksik olan ya da sözleri kendi renginde okunamayan bir tasarım orada reddedilir.
- Resimler tarayıcıdan yeniden çizilmiş bir PNG olarak çıkar, sunucu da yalnızca onu görmek için gerekeni saklar. `image/png` olarak ve yalnızca sahibine geri gelirler.
- URL'den gelen bir resim, tasarımda yazan ya da parametresinin örneğindeki alan adında durur. Sunucu başka alan adı taşıyan bir değeri reddeder. `mail-view.tsx` bu resimleri referrer göndermeden ister.
- QR kodu bir `https` bağlantısı ya da harf ve rakamlardan oluşan bir kod taşır. Oyuncunun yazdığı bir parametre orada duramaz, sunucu her e-postanın değerleriyle onu yeniden kontrol eder.
- Kod taşıyan e-postada QR kodu da URL'den resim de yoktur, yani içindeki hiçbir şey bir yere götürmez.
- Buradaki kontroller (harf sayısı, adetler, kontrast, sürgülerin aralıkları) kolaylık içindir. Sunucu her alanı yeniden kontrol eder.

## Performans sınırları

Deneme 700 ms'de bir sorulur. Önizleme yalnızca göz açıkken, değişiklikten 150 ms sonra istenir. Bir resim yola çıkmadan önce en fazla 1000 piksel genişliğinde ve 195.000 bayttır. Bir oyunun en fazla 50 şablonu vardır, bu yüzden liste sayfalı değildir; bir kart tek dilde altı satır taşır. Bileşenler seçili parçayı yeniden çizimle değil, iki stil ayarlayarak izler. QR kodlarını panel kendisi çizer, sunucudan istemez; kareleri yalnızca metin, şekiller ya da logo değişince yeniden hesaplanır.

## Testler

Bu klasörde test dosyası yok. Çağırdığı route'ları `Ansekai/backend/tests/e2e/game_mail.py`, Ansekai'den alınan bir adresinkileri yanındaki `ready_mail.py` kapsar, testlerin e-posta sunucusu `mailserver.py` içindedir; şablon kurallarını `Ansekai/backend/tests/game_mail_test.cpp`, sunucunun QR kodlarını ve kestiği resimleri `Ansekai/backend/tests/mail_pictures_test.cpp` dener.

## Nasıl eklenir / değiştirilir

1. Sunucunun yeni bir kodu: metni `saveErrors`, `readyErrors`, `testErrors` ya da `stages`'e (`words.ts`) veya `templateErrors`'a (`templates.ts`) ekle.
2. Yeni parça türü: `PartType`, `partNames`, `fresh` (`templates.ts`), `boxOf` (`mail-view.tsx`), bileşeni (`inspector.tsx`), bir simge ve sunucu (`template.hpp`, `template.cpp` içindeki `kinds`, `page.cpp` içindeki `cell`).
3. Bir parçaya yeni görünüm: `Part` ve `fresh` içindeki alan, `inspector.tsx` içindeki girdisi, `boxOf` ya da `placeOf` ve sunucuda aynı yerler.
4. Yeni parametre türü: `ParameterKind`, `kindNames` ve değerinin nerede durabileceğine dair bir kuralla sunucu.
5. Sunulacak yeni dil: `languageCodes`, son satırlar için de `page.cpp` içindeki `kFoot`.
6. Yeni başlangıç şablonu: `starters` içine bir girdi.
7. E-postanın çizimindeki bir sayı: `mail-view.tsx` ve `page.cpp` birlikte, QR kodunda `qr-picture.tsx` ve `qr_picture.cpp`.
8. Yeni yazı tipi: `fonts.ts` içine ve `page.cpp` içindeki `fonts()`'a aynı girdi. QR koduna yeni şekil: `qr-picture.tsx`, `inspector.tsx`, `qr.hpp` ve `qr_picture.cpp`.
9. Taslakta yeni bir değişiklik: `draft.ts` içinde yeni taslak döndüren bir fonksiyon, `change` ile çağrılır, küçük küçük geliyorsa bir `group` ile.
10. Bir e-postanın HTML'ini gösteren her şey `framed`'den geçip `sandbox=""` olan bir çerçeveye girer.
Async sunucu bileşenlerinin etrafında `Suspense` tut. Her değişiklik için CHANGELOG.md'de Unreleased altına bir satır ekle.
