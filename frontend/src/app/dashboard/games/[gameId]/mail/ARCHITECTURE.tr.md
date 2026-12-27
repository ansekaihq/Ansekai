# Mimari: panel oyun Mail sayfası

Klasör: `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail`. Fonksiyon ayrıntıları: [part-1](../../../../../../../guide/tr/frontend-dashboard-game-mail/part-1.md) (adresler, şablon listesi, kodların görünümü) ve [part-2](../../../../../../../guide/tr/frontend-dashboard-game-mail/part-2.md) (tasarım ekranı). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-mail/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Sözlük: **adres** = sahibin bağladığı e-posta hesabı, oyun ondan gönderir. **ana adres** = oyuncuların kodlarını gönderen adres. **şablon** = parçalardan ve parametrelerden oluşan e-posta, kod onu adıyla gönderir. **aşama** = bir e-postanın durduğu adım.

## Nedir

Ansekai panelinde bir oyunun Mail sayfası. Oyunun sahibi e-posta hesaplarını bağlar, dener, şablonlar tasarlar ve kod taşıyan e-postalara bir renk ve bir logo verir. `Ansekai/backend/src/game_mail/routes.cpp` içindeki route'ların üstünde ince bir istemcidir: her şeyi sunucu kontrol eder, saklar, HTML'i yazar ve e-postaları gönderir.

## Parçalar ve nasıl konuşurlar

```
page.tsx (sunucu) --> getGame, oyun yoksa redirect
   |-- MailAccounts (istemci) --> Row, <dialog>, ConfirmDialog
   |        '-- words.ts: saveErrors, stageText, guessPerDay
   '-- MailTemplates (istemci) --> liste, ConfirmDialog
            '-- MailLook (istemci) --> picture.ts, templates.ts (framed)
[templateId]/page.tsx (sunucu) --> getGame, oyun yoksa redirect
   '-- Designer (istemci) --> templates.ts (türler, başlangıçlar, metinler, framed), picture.ts, words.ts
../kumi-area.tsx --> Account ve Listed türleri (yalnızca tür)
```

Sunucu bileşenleri yalnızca kimlikleri geçirir. İstemci bileşenleri `/api/game/mail...` çağırır, `frontend/next.config.ts` içindeki `rewrites()` bunu backend'e yönlendirir. Home'u ağın başka bir sunucusu olan oyuna o sunucu cevap verir, çağrıyı main iletir.

## Ana veri akışları

Adres bağlama ve deneme:

```
pencere -> POST save {accountId ya da "", address, senderName, host, port, username, password, perDay}
   oldu       -> sayfanın tamamı geri gelir -> setPage
   reddedildi -> saveErrors[kod]
"Send a test" -> POST test {accountId, language} -> {test: numara}
   her 700 ms GET test?test=numara -> waiting | sent | unsure | failed + aşama + üç rakam
   bitti -> satırda gösterilir, sayfa yeniden istenir
```

Şablon tasarlama:

```
yazma -> draft -> 350 ms -> POST preview {content} -> {subject, html} -> framed(html) -> <iframe sandbox="">
Save  -> POST template/save {templateId ya da "", name, content} -> kaydedilen şablon, yeni şablonda tarayıcıdaki adres değişir
Send it to me -> kaydeder -> POST test {accountId, templateId, language} -> yukarıdaki gibi sorulur
resim -> pictureOf(dosya): base64 olarak küçük PNG -> POST image -> id -> part.image
```

Kod taşıyan e-postaların görünümü: bir renk ve bir resmin id'si. Önizleme değişiklikten 300 ms sonra aynı route'tan, `content` yerine `look` ile gelir; `POST look` ile kaydedilir.

## Durum nerede yaşar

- Gerçek veri: backend veritabanı (hesaplar, sürümleriyle şablonlar, resimler, görünüm, sıradaki e-postalar). Tarayıcıda hiçbir şey saklanmaz.
- Tarayıcı belleği: `MailAccounts` ve `MailTemplates` içindeki `page` sunucunun son cevabıdır. `form` açık penceredir. `Designer` içindeki `draft` yazılmakta olan, `saved` ise sunucudaki haldir.
- Parola yalnızca `form` içindedir, yazılmasından pencere kapanana kadar. Sunucunun hiçbir cevabında parola yoktur.
- URL: `/mail/new` kaydedilmemiş bir şablondur, ilk kayıttan sonra yolda id'si durur.

## Thread'ler ve kilitler

Tarayıcı kodu tek thread'lidir. Yeni bir önizleme başlayınca öncekini bir `AbortController` bitirir, böylece eski bir cevap yenisinin üstüne gelmez. Yükleme effect'leri sayfa gittikten sonra gelen cevapları kullanmaz. `pending`, kayıt ya da deneme sürerken düğmeleri kapatır. Aynı şablonu kaydeden iki sekmede sonraki kayıt en yeni sürüm olur.

## Nasıl bozulur, nasıl toparlanır

- Oyun yoksa: iki sayfa da `/dashboard`'a yönlendirir.
- Liste yüklenmezse (örneğin oyunun sunucusu güncellenirken): bir metin bunu söyler, sayfayı yeniden yüklemek yeterlidir.
- Reddedilen kayıt: kodun metni görünür, form ya da taslak yazıldığı gibi kalır.
- Başarısız deneme hangi aşamada durduğunu ve ne yapılacağını söyler. E-posta sunucusunun kendi metni panele gelmez, yalnızca üç rakamı gelir.
- Haber alınamayan deneme: satır 290 sorudan sonra çok uzun sürdüğünü, tasarım ekranı 180 sorudan sonra hâlâ yolda olduğunu söyler.
- Sunucunun reddettiği taslak: metni çerçevenin üstünde durur, son iyi önizleme kalır.
- Silinmiş şablon: tasarım ekranının yerinde bir metin görünür.

## Güvenlik sınırları

- Güvendiği: backend. Her route yalnızca oturum açmış oyun sahibini kabul eder, deploy anahtarı ya da bir program oraya giremez.
- Parola sunucuya bir kez gider ve orada tek bir sunucu, port ve kullanıcı adı için kilitli tutulur. Bunlardan biri değişince yeniden sorulur.
- Panel e-postanın HTML'ini yazmaz ve kendi sayfasına koymaz. Sunucunun yazdığı, `sandbox=""` olan ve betiğe de isteğe de izin vermeyen bir Content Security Policy taşıyan çerçeveye girer.
- Resimler tarayıcıdan yeniden çizilmiş bir PNG olarak çıkar, sunucu da yalnızca onu görmek için gerekeni saklar.
- Buradaki kontroller (`maxLength`, parça ve parametre sayıları, üç port) kolaylık içindir. Sunucu her alanı yeniden kontrol eder.
- Adreslerdeki ve şablonlardaki metinleri React gösterir ve kaçırır (escape).

## Performans sınırları

Deneme 700 ms'de bir sorulur. Önizlemeler değişiklik olmadan 300 ms (görünüm) ve 350 ms (tasarım ekranı) bekler. Bir resim yola çıkmadan önce en fazla 1000 piksel genişliğinde ve 195.000 bayttır, logo 480 piksel genişliğindedir. Bir oyunun en fazla 50 şablonu vardır, bu yüzden liste sayfalı değildir.

## Testler

Bu klasörde test dosyası yok. Çağırdığı route'ları `Ansekai/backend/tests/e2e/game_mail.py` kapsar, testlerin e-posta sunucusu `mailserver.py` içindedir; şablon kurallarını `Ansekai/backend/tests/game_mail_test.cpp` dener.

## Nasıl eklenir / değiştirilir

1. Sunucunun yeni bir kodu: metni `saveErrors` ya da `stages`'e (`words.ts`) veya `templateErrors`'a (`templates.ts`) ekle.
2. Adrese yeni alan: `Account`, `Form`, `empty`, pencerede bir girdi, `routes.cpp` içindeki `save`; onun için parola yeniden yazılmalıysa `moved` de.
3. Yeni parça türü: `PartType`, `partNames`, `designer.tsx` içindeki alanları ve sunucu (`template.hpp`, `template.cpp`).
4. Yeni parametre türü: `ParameterKind`, `kindNames` ve değerinin nerede durabileceğine dair bir kuralla sunucu.
5. Yeni başlangıç şablonu: `starters` içine bir girdi.
6. Bir e-postanın HTML'ini gösteren her şey `framed`'den geçip `sandbox=""` olan bir çerçeveye girer.
Async sunucu bileşenlerinin etrafında `Suspense` tut. Her değişiklik için CHANGELOG.md'de Unreleased altına bir satır ekle.
