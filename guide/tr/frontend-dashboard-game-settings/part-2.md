# frontend-dashboard-game-settings — bölüm 2: Mail sekmesi (bağlı e-posta adresleri)

## Bu bölüm nedir

Ansekai, web paneli olan bir oyun backend'idir. Bu bölüm bir oyunun ayarlarındaki Mail sekmesidir, adresi `/dashboard/games/<gameId>/settings?tab=mail`. Dosyalar `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings` içindedir.

Sekmede tek bir kart vardır, **Addresses**: oyunun e-posta gönderdiği hesaplar. Oyunun sahibi bir sağlayıcıdaki hesabını bağlar, deneme gönderir ve günün nasıl geçtiğini görür. E-postaların kendisi [Mail sayfasında](../frontend-dashboard-game-mail/README.md) tasarlanır.

Basit sözlük:

- **SMTP**: e-posta sağlayıcısının e-postaları teslim aldığı protokol. Sağlayıcı bir sunucu adı, bir port, bir kullanıcı adı ve bir parola verir.
- **Adres** ya da **hesap**: oyunun bağladığı tek bir e-posta hesabı, örneğin `no-reply@yourgame.com`.
- **Ana adres**: oyuncuların kodlarını gönderen adres (unutulan parola, e-postayı kanıtlama ve değiştirme). Hiç adres vermeyen kod da ondan gönderir.

E-postalar oyunun sahibinin hesabından çıkar. Ansekai bunların hiçbirini kendi e-posta sunucusundan göndermez.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/settings?tab=mail       (page.tsx, bölüm 1'e bakın)
   '-- MailAccounts   (istemci)
         GET  /api/game/mail?id=G            -> { accounts, most, testTo }
         Save    -> POST /api/game/mail/save    -> yine aynı cevap
         Remove  -> POST /api/game/mail/delete  -> yine aynı cevap
         Main    -> POST /api/game/mail/main    -> yine aynı cevap
         Test    -> POST /api/game/mail/test    -> { test }
                    GET  /api/game/mail/test?id=G&test=N   "waiting" bitene kadar her 700 ms
                    GET  /api/game/mail?id=G
```

Hiç adres yokken çalışan bir e-postaya:

1. Oyunun sahibi "Connect an address" düğmesine basar; adresi, e-posta sunucusunu, kullanıcı adını, parolayı ve sağlayıcının günde kaç e-posta aldığını yazar.
2. Oyunun ilk adresi kendiliğinden ana adres olur. Etiketi "Not tested yet"tir ve hiçbir şey göndermez.
3. "Send a test", sahibin Ansekai hesabının e-postasına bir deneme gönderir. E-posta sunucusu onu aldıysa adres "Works" olur ve oyun ondan gönderebilir. Almadıysa satır hangi adımda durduğunu söyler.
4. Bundan sonra oyuncular kod isteyebilir, kod ve Kumi de Mail sayfasındaki şablonları gönderebilir.

Hiç adres bağlı değilse, biri durduysa ya da ana adres denenmediyse Mail sayfası bir notla buraya yönlendirir.

## Dosyalar

### `mail-accounts.tsx`: bağlı adresler

Bir istemci bileşenidir. Addresses kartını, adres bağlama ve düzenleme penceresini ve silmeden önceki soruyu içerir. Sunucunun söylediklerinin metinleri `../mail/words.ts` içinden gelir, [Mail sayfasına](../frontend-dashboard-game-mail/part-1.md#wordsts-sunucunun-kodları-ne-demek) bakın.

#### `type Account`
Sunucunun gönderdiği haliyle tek bir adres. İçinde parola yoktur. Bu türü Mail sayfası ve Kumi düzenleyicisi de kullanır.

| Alan | Anlamı |
|---|---|
| `id`, `address`, `senderName` | gönderen kim |
| `host`, `port`, `username` | e-posta sunucusu nerede ve orada kim oturum açıyor |
| `perDay` | sağlayıcının günde kaç e-posta aldığı, sahibi yazmıştır |
| `main` | kodları ve kodun adres vermeden gönderdiklerini gönderir |
| `tested` | bu ayarlarla bir deneme gitmiştir |
| `overPlan` | plandaki adres sayısı oyundakinden azdır, bu adres bekler |
| `restUntil` | e-posta sunucusunun bir hatasından sonra adres dinlenirken dolu olur |
| `lastStage`, `lastCode`, `lastErrorAt` | son e-postanın durduğu yer ve e-posta sunucusunun söylediği üç rakam |
| `lastSentAt`, `sentToday`, `waiting` | gönderimin durumu, `sentToday` son 24 saati sayar |

#### `type Page`, `type Form`, `type TestState` (özel)
`Page` sunucunun cevabıdır: `accounts`, `most` (planın bir oyun için verdiği adres sayısı) ve `testTo` (denemenin gittiği e-posta). `Form` pencerenin tuttuğu şeydir, her alanı metindir. `TestState`, `{ state, stage, code }` biçimindedir; `state` `waiting`, `sent`, `unsure` ya da `failed` olur.

#### `empty`, `ports`, `askEvery`, `looks` (sabitler)
`empty`, portu 465 olan yeni adres formudur. `ports`, sunucunun kabul ettiği üç porttur: 465, 587 ve 2525. `askEvery`, bir deneme hakkındaki iki soru arasındaki 700 ms'dir; `looks` en fazla kaç kez sorulacağıdır, 290 kez, yani yaklaşık üç buçuk dakika.

#### `MailAccounts({ gameId })`
Durum: `page` (yüklenene kadar null), `missing` (yüklenmedi), `form` (pencere kapalıyken null), `removing` (sorudaki adres), `pending`, `error`, `tests` (adres başına denemenin durumu). `dialog`, `<dialog>`'un ref'idir.

- Yükleme effect'i: `GET /api/game/mail?id=`. Hata `missing`'i ayarlar ve kartın yerine bunu söyleyen bir metin gelir. Sayfa gittikten sonra gelen cevap kullanılmaz (`here`).
- Pencere effect'i: `form` dolunca `showModal()`.
- `change(route, body)`: `/api/game/mail/<route>` adresine (`save`, `delete` ya da `main`) `{ gameId, ...body }` gönderir (POST). Cevap sayfanın tamamıdır ve `page`'in yerine geçer. Reddedilen istek `saveErrors` ile söze çevrilir. İşin olup olmadığını döndürür.
- `test(account)`: hesap ve `language: "en"` ile `/api/game/mail/test`'e POST eder. Cevapta bir numara vardır ve sayfa 700 ms'de bir ona ne olduğunu sorar. Durum artık `waiting` değilse satırda gösterilir ve liste yeniden yüklenir, böylece adresin etiketi doğru olur. 290 sorudan sonra ya da ağ yokken `late` gösterir. Deneme başlamadan önceki iki kodun kendi metni vardır: `too_many_requests` (saatte on deneme) ve `test_waits` (sonuncusu hâlâ yolda).
- `submit(event)`: formu `port` ve `perDay` sayı olacak şekilde kaydeder. Olduysa bu adresin eski deneme durumu silinir ve pencere kapanır.
- `set(change)`: formun bir parçasını değiştirir.
- `editing`, `moved`, `full` (her çizimde hesaplanır): düzenlenen adres; sunucu, port ya da kullanıcı adı kayıtlı olandan farklı mı, öyleyse parola yeniden yazılmalıdır; planda bir adreslik daha yer yok mu, yoksa düğme kapalıdır.

Çizdiği: boş liste, dolu plan ya da yeri olan liste için ayrı ipucu metniyle kart; adres başına bir `Row`; oyuncuların göreceği adres, gönderen adı, e-posta sunucusu, port (`Segmented`), kullanıcı adı, parola ve günlük e-posta sayısı alanlarıyla pencere; silmeden önce, adresle birlikte kaç bekleyen e-postanın gideceğini söyleyen `ConfirmDialog`. Parolanın altındaki satır, onun kilitli tutulduğunu ve bir daha gösterilmediğini, yalnızca gönderebilen bir anahtarın posta kutusunun parolasından daha iyi olduğunu söyler. Sunucu alanından çıkınca günlük sayı hâlâ boşsa oraya bir tahmin yazılır (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (özel)
Tek bir adres. Etiket sırasıyla şunlardan birini söyler: "Your plan has no room for it" (`overPlan`), "Waits" (dinleniyor), "Works" (denendi) ya da "Not tested yet". Kodları gönderen adresin ikinci bir etiketi vardır. Bir çubuk `perDay` içinden `sentToday`'i gösterir. Altında denemenin sonucu, o yoksa adresin son sorunu (`stageText`) durur. Düğmeler: "Send a test" (hiç denenmediyse koyu olan budur), "Edit", "Send the codes from here" (ana adreste yoktur) ve "Remove".

### `mail-accounts.module.css`: sekmenin stilleri

`own` adıyla içe aktarılır. Gruplar: yuvarlak düğmeler (`add`, `save`, `actions`, `rowActions`, `remove`), etiketleri ve günün çubuğuyla adres satırları (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), mesajlar (`ok`, `note`, `problem`) ve pencere (`dialog`, `fields`, `ports`). `40rem`'de pencerenin iki sütunu tek sütun olur. Az hareket isteyen biri için çubuk kaymaz.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `ports` | 465, 587, 2525 | e-posta sunucusunun portları |
| `askEvery` / `looks` | 700 ms / 290 | denemenin nasıl izlendiği |
| adres alanı | en fazla 254 harf | HTML özniteliği |
| gönderen adı alanı | en fazla 60 harf | HTML özniteliği |
| sunucu alanı | en fazla 253 harf | HTML özniteliği |
| kullanıcı adı ve parola alanları | en fazla 256 harf | HTML özniteliği |
| günlük e-posta | 1 ile 10.000.000 | HTML özniteliği |
| bir oyunun adresleri | Solo 1, Studio 5, Live'da plan sınırı yok | sunucudan `most` olarak gelir, en fazla 100 |
| denemeler | saatte 10 | sunucu, sahibin hesabı başına sayar, düzenleyicidekilerle birlikte |

## Dikkat edilmesi gerekenler

- Bir adres, deneme gitmeden hiçbir şey göndermez. Adres, sunucu, port, kullanıcı adı ya da parola değişince yeniden "Not tested yet" olur.
- Parola tek yöne gider: forma yazılır ve sunucuya gönderilir, hiçbir cevapta geri gelmez. Parolası boş bırakılan bir düzenleme kayıtlı olanı korur, yeter ki sunucu, port ve kullanıcı adı aynı kalsın.
- Sunucu, port ya da kullanıcı adı değişince parola yeniden yazılmalıdır. Parola yalnızca kaydedildiği sunucuya gider.
- `sentToday` takvim günü değil, son 24 saattir.
- Günlük e-postaların son beşte biri oyuncuların kodlarına kalır. Kodun gönderdikleri bundan önce durur ve bekler.
- `change` bütün sayfanın yerine cevabı koyar. Tek bir adresin kopyasını başka bir durumda tutmayın; `form` bilerek kopyadır, çünkü üzerine yazılmaktadır.
- Satır, adres yeniden kaydedilene kadar son denemenin durumunu gösterir, liste daha yeni bir şey söylese bile.

## Nasıl değiştirilir

1. **Adrese alan eklemek.** `Account`, `Form` ve `empty`'ye ekleyin, pencereye bir girdi koyun ve `backend/src/game_mail/routes.cpp` içindeki `save`'de okuyun. Parolanın nereye gittiğini değiştiriyorsa `moved`'a da ekleyin.
2. **Port eklemek.** Buradaki `ports` ve `backend/src/game_mail/accounts.cpp` içindeki `kPorts`.
3. **Sunucunun yeni bir koduna metin ya da bir sağlayıcı için tahmin eklemek.** İkisi de `../mail/words.ts` içindedir.
4. Her değişiklikten sonra `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
