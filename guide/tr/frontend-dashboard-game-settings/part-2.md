# frontend-dashboard-game-settings — bölüm 2: Mail sekmesi (bir oyunun e-posta adresleri)

## Bu bölüm nedir

Ansekai, web paneli olan bir oyun backend'idir. Bu bölüm bir oyunun ayarlarındaki Mail sekmesidir, adresi `/dashboard/games/<gameId>/settings?tab=mail`. Dosyalar `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings` içindedir.

Bir oyun iki tür adresten gönderebilir ve her birinin bir kartı vardır:

- **Address from Ansekai**: sunucunun bir domain'inin altında bir ad, örneğin `yourgame@ansekai.games`. Oyunun sahibi yalnızca adı seçer. Bu kart, sunucunun admin'i bu adresleri açtıysa görünür.
- **Your own mail accounts**: sahibin bir e-posta sağlayıcısında zaten olan hesapları. İlk kart yoksa adı "Addresses" olur.

İkisinde de oyunun sahibi deneme gönderir ve günün nasıl geçtiğini görür. E-postaların kendisi [Mail sayfasında](../frontend-dashboard-game-mail/README.md) tasarlanır.

Basit sözlük:

- **SMTP**: e-posta sağlayıcısının e-postaları teslim aldığı protokol. Sağlayıcı bir sunucu adı, bir port, bir kullanıcı adı ve bir parola verir.
- **Kendi hesabı**: oyunun bağladığı tek bir e-posta hesabı, örneğin `no-reply@yourgame.com`.
- **Ansekai'den alınan adres**: kodda adı `ready`'dir, çünkü hemen çalışır. Bir oyunun en fazla bir tane olur.
- **Testçi**: bu geliştiricinin deneme e-postalarına evet demiş kişi. Ansekai'den alınan bir adresin denemeleri başka kimseye gitmez.
- **Ana adres**: oyuncuların kodlarını gönderen adres (unutulan parola, e-postayı kanıtlama ve değiştirme). Hiç adres vermeyen kod da ondan gönderir.

Kendi hesabının e-postaları sahibin sağlayıcısından çıkar. Ansekai'den alınan bir adresinkiler main sunucusu ve Amazon SES üzerinden gider, her biri de biraz para tutar. Sunucuların bunu nasıl yaptığı [e-postaların 3. bölümündedir](../backend-game-mail/part-3.md).

## Baştan sona nasıl çalışır

```
/dashboard/games/G/settings?tab=mail       (page.tsx, bölüm 1'e bakın)
   '-- MailAccounts   (istemci)
         GET  /api/game/mail?id=G            -> { accounts, most, testTo, ready }
         Save    -> POST /api/game/mail/save    -> yine aynı cevap
         Remove  -> POST /api/game/mail/delete  -> yine aynı cevap
         Main    -> POST /api/game/mail/main    -> yine aynı cevap
         Test    -> POST /api/game/mail/test    -> { test }
                    GET  /api/game/mail/test?id=G&test=N   "waiting" bitene kadar her 700 ms
                    GET  /api/game/mail?id=G
         '-- ReadyAddress    yalnızca main cevap verince:
               GET  /api/mail/ready?game=G      -> ad, gün, testçiler, onu tutan şeyler
               Ad        -> POST /api/game/mail/ready    -> yine /api/game/mail'in cevabı
               Testçiler -> POST /api/mail/testers ve /api/mail/testers/remove -> { testers }
               Fazlası   -> POST /api/mail/limit         -> { request }
```

`/api/game/mail...` isteklerine oyunun yaşadığı sunucu cevap verir. `/api/mail/...` isteklerine main cevap verir, çünkü bir gün hesabın bütün oyunları için birlikte sayılır.

Hiç adres yokken, kendi hesabınla çalışan bir e-postaya:

1. Oyunun sahibi "Connect an address" düğmesine basar; adresi, e-posta sunucusunu, kullanıcı adını, parolayı ve sağlayıcının günde kaç e-posta aldığını yazar.
2. Oyunun ilk adresi kendiliğinden ana adres olur. Etiketi "Not tested yet"tir ve hiçbir şey göndermez.
3. "Send a test", sahibin Ansekai hesabının e-postasına bir deneme gönderir. E-posta sunucusu onu aldıysa adres "Works" olur ve oyun ondan gönderebilir. Almadıysa satır hangi adımda durduğunu söyler.
4. Bundan sonra oyuncular kod isteyebilir, kod ve Kumi de Mail sayfasındaki şablonları gönderebilir.

Ansekai'den alınan bir adresle yol daha kısadır:

1. "Get an address"; @ işaretinin önündeki adı, gönderenin adını ve cevapları kimin alacağını sorar. Denemesiz, hemen çalışır ve oyunun ana adresi yoksa ana adres olur.
2. Solo gibi günlük maili olmayan bir planda yalnızca deneme gönderir, bu yüzden orada ana adres olmaz. Diğer her planda oyunculara gönderir ve ana adresi olmayan bir oyunda kendiliğinden ana adres olur.
3. Denemeler sahibine gider. Başka herkes önce bir davet alır ve evet demek zorundadır.

Oyunun hiç adresi yoksa, kendi hesaplarından biri durduysa ya da kodları gönderen bir adres yoksa Mail sayfası bir notla buraya yönlendirir.

## Dosyalar

### `mail-accounts.tsx`: bağlı adresler

Bir istemci bileşenidir, Mail sekmesinin tamamı. İki tür adresi de yükler; kendi hesaplarının kartını, birini bağlama ve düzenleme penceresini ve silmeden önceki soruyu içerir. Öteki kart [`ReadyAddress`](#ready-addresstsx-ansekaiden-alınan-adres)'tir. Sunucunun söylediklerinin metinleri `../mail/words.ts` içinden gelir, [Mail sayfasına](../frontend-dashboard-game-mail/part-1.md#wordsts-sunucunun-kodları-ne-demek) bakın.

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
| `kind` | `ready` Ansekai'den alınan bir adrestir, `own` sahibin bir e-posta hesabı. Eski sürümdeki bir sunucu onu göndermez |
| `replyTo` | cevapların gittiği yer, yalnızca Ansekai'den alınan bir adreste |
| `textsRestUntil` | yalnızca kodun e-postaları beklerken, kodlar giderken dolu olur |

#### `type Page`, `type Form` (özel), `type TestState`
`Page` sunucunun cevabıdır: `accounts`, `most` (planın bir oyun için verdiği kendi hesabı sayısı), `testTo` (denemenin gittiği e-posta) ve `ready` (oyunun sunucusu Ansekai'den alınan adresleri tanır). `Form` pencerenin tuttuğu şeydir, her alanı metindir. `TestState`, `{ state, stage, code, to }` biçimindedir; `state` `waiting`, `sent`, `unsure` ya da `failed` olur, `to` denemenin gittiği testçidir. Onu `ReadyAddress` da kullanır.

#### `empty`, `ports`, `askEvery`, `looks` (sabitler)
`empty`, portu 465 olan yeni adres formudur. `ports`, sunucunun kabul ettiği üç porttur: 465, 587 ve 2525. `askEvery`, bir deneme hakkındaki iki soru arasındaki 700 ms'dir; `looks` en fazla kaç kez sorulacağıdır, 290 kez, yani yaklaşık üç buçuk dakika.

#### `MailAccounts({ gameId })`
Durum: `page` (yüklenene kadar null), `ready` (main'in Ansekai'den alınan adres hakkında söylediği, yoksa null), `missing` (sayfa yüklenmedi), `form` (pencere kapalıyken null), `removing` (sorudaki adres), `pending`, `error` (kendi hesaplarının), `readyError` (öteki kartın), `tests` (adres başına denemenin durumu). `dialog`, `<dialog>`'un ref'idir.

- Yükleme effect'i: `GET /api/game/mail?id=`, cevap `ready` diyorsa `askReady` de. İlkinin hatası `missing`'i ayarlar ve kartın yerine bunu söyleyen bir metin gelir. Sayfa gittikten sonra gelen cevap kullanılmaz (`here`).
- Pencere effect'i: `form` dolunca `showModal()`.
- `change(route, body, tell)`: `/api/game/mail/<route>` adresine (`save`, `ready`, `delete` ya da `main`) `{ gameId, ...body }` gönderir (POST). Cevap sayfanın tamamıdır ve `page`'in yerine geçer. Reddedilen istek `saveErrors` ya da `readyErrors` ile söze çevrilir; öteki adresin kartı istediyse `tell`'e gider. İşin olup olmadığını döndürür.
- `tellOurs(word)`: Ansekai'den alınan adresin kartında bir reddin sözleri.
- `lookAgain()`: bir değişiklikten ya da denemeden sonra main'e yeniden sorar, çünkü sayıları artık başkadır. Cevap gelmezse son sayılar kalır.
- `test(account, to)`: hesap ve `language: "en"` ile, bir testçi için `to` ile birlikte `/api/game/mail/test`'e POST eder. Cevapta bir numara vardır ve sayfa 700 ms'de bir ona ne olduğunu sorar. Durum artık `waiting` değilse satırda gösterilir ve liste yeniden yüklenir, böylece adresin etiketi doğru olur. 290 sorudan sonra ya da ağ yokken `late` gösterir. Bir denemeyi daha başlamadan durduran şeyin metni `testErrors`'tadır, örneğin `test_waits` (sonuncusu hâlâ yolda).
- `submit(event)`: formu `port` ve `perDay` sayı olacak şekilde kaydeder. Olduysa bu adresin eski deneme durumu silinir ve pencere kapanır.
- `set(change)`: formun bir parçasını değiştirir.
- `ours`, `accounts`, `editing`, `moved`, `full` (her çizimde hesaplanır): Ansekai'den alınan adres; geri kalan hepsi, yani kendi hesapları; düzenlenen adres; sunucu, port ya da kullanıcı adı kayıtlı olandan farklı mı, öyleyse parola yeniden yazılmalıdır; planda bir hesaplık daha yer yok mu, yoksa düğme kapalıdır. Ansekai'den alınan bir adres planda yer tutmaz.

Çizdiği: main cevap verdiyse `ReadyAddress`, oyunun böyle bir adresi varken admin onları kapattıysa "Turned off" etiketli küçük bir kart (üç gün içinde yeniden açılırlarsa bekleyen e-postaların yine gideceğini söyler, tek düğmesi "Remove"dur); boş liste, dolu plan ya da yeri olan liste için ayrı ipucu metniyle kendi hesaplarının kartı; adres başına bir `Row`; oyuncuların göreceği adres, gönderen adı, e-posta sunucusu, port (`Segmented`), kullanıcı adı, parola ve günlük e-posta sayısı alanlarıyla pencere; silmeden önce, adresle birlikte kaç bekleyen e-postanın gideceğini söyleyen `ConfirmDialog`. Parolanın altındaki satır, onun kilitli tutulduğunu ve bir daha gösterilmediğini, yalnızca gönderebilen bir anahtarın posta kutusunun parolasından daha iyi olduğunu söyler. Sunucu alanından çıkınca günlük sayı hâlâ boşsa oraya bir tahmin yazılır (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (özel)
Tek bir adres. Etiket sırasıyla şunlardan birini söyler: "Your plan has no room for it" (`overPlan`), "Waits" (dinleniyor), "Works" (denendi) ya da "Not tested yet". Kodları gönderen adresin ikinci bir etiketi vardır. Bir çubuk `perDay` içinden `sentToday`'i gösterir. Altında denemenin sonucu, o yoksa adresin son sorunu (`stageText`) durur. Düğmeler: "Send a test" (hiç denenmediyse koyu olan budur), "Edit", "Send the codes from here" (ana adreste yoktur) ve "Remove".

### `ready-address.tsx`: Ansekai'den alınan adres

`MailAccounts`'ın çizdiği bir istemci bileşeni. Main'in sayılarının kopyasını tutmaz: `ready` içeri gelir, değişiklikler `onChange` ile yukarı gider.

#### `ReadyAddressProps`, `number`, `post(route, body)` (özel)
Prop'lar: `ready` (main'in söylediği), `account` (adresin satırı, oyunun adresi yokken eksik), `test`, `error`, `pending` ve `onSave`, `onTest`, `onMain`, `onRemove`, `onChange` işlevleri. `post`, `/api/mail/<route>` adresine JSON gönderir; işin olup olmadığını ve cevabı döndürür.

#### `ReadyAddress(props)`
Adres yokken: bunun ne olduğunu ve 1.000 e-postanın kaç para tuttuğunu söyleyen bir satır ve "Get an address". Adres varken: adres, cevapları kimin aldığı, etiketleri, günü, onu tutan her şey, bir denemenin sonucu ve "Send a test", "Edit", "Send the codes from here", "Remove" düğmeleri. Altta testçiler durur.

- Birden fazla testçi varsa "Send a test" `PickTester`'ı açar, yoksa deneme hemen sahibine gider.
- "Send the codes from here" ana adreste ve yalnızca deneme gönderen bir planda yoktur.
- Admin'in geri aldığı bir ad bunu söyler: oyunun sahibi adresi kaldırır ve başka adla bir tane alır.
- Artık testçi olmayan bir cevap adresi, hiç kimse olarak gösterilir.
- "Remove"dan önceki soru kaç e-postanın onu beklediğini ve adın bu oyunda kaldığını söyler.

#### `waits(account)`, `State({ ready, account })`, `stoppedText(ready)` (özel)
`State` etikettir. Şunlardan doğru olan ilki geçerlidir: "Taken away" (geri alındı), "Stopped" (durduruldu), "Only codes" (kodun e-postaları durduruldu), "Only tests" (günlük maili olmayan bir plan), "Waits" (gün bitti), "Only codes today" (kodun e-postalarının payı bitti), "Waits" (kısa bir süre dinleniyor), "Works". `stoppedText` neden durdurulduğunu (spam, olmayan adresler, Amazon, elle) ve neyin sürdüğünü söyler.

#### `Day({ ready, account })` (özel)
Son 24 saatin çubuğu. Dörtte üçü kodun gönderdikleri içindir, son çeyrek kodlara ayrılır ve ayrı çizilir. Altındaki metin kaç tanesinin gittiğini, kaçının hesabın öteki oyunlarından geldiğini ve kaçının beklediğini söyler.

#### `More({ ready, onAsk })` (özel)
`MoreForm`'a götüren satır. Bir istek beklerken onun yerine kaç tane istendiğini söyler, bir retten sonra önce onu söyler. Günlük maili olmayan bir planda oyunun oyunculara yazması gerekip gerekmediğini sorar. Ad geri alındıysa ya da bütün e-postalar durdurulduysa yoktur, o zaman daha büyük bir sayı hiçbir şeyi değiştirmezdi.

#### `Testers({ ready, onChange })` (özel)
Testçilerin durumlarıyla listesi, birini davet etmek için bir alan, bir davet cevapsız kaldıysa "Invite again" ve "Remove". Her cevap listenin tamamıdır. Bir reddin metni `readyErrors`'tan gelir.

#### `useOpenDialog()` (özel)
Hemen açılan bir `<dialog>`. Yanına basmak onu kapatır, ama içeride başlayan bir basış kapatmaz, örneğin bir metni kenara kadar seçmek.

#### `NameForm(props)` (özel)
Ad, gönderen ve cevaplar için pencere. Bir oyuncu e-posta aldıktan sonra ad değiştirilemez (`ready.used`), oyuncular onu artık tanır. Denemeler sayılmaz. Cevaplar hiç kimseye, sahibine ya da bir testçiye gider. Bir ret, sözle pencerede kalır.

#### `MoreForm({ ready, onChange, onClose })` (özel)
Günde daha fazla e-posta için pencere: şimdikinden büyük bir sayı ve ne için oldukları. Ona admin cevap verir, geliştiriciye bir e-posta gelir.

### `pick-tester.tsx`: denemeyi kim alır

#### `PickTester({ testers, onPick, onClose })`
Evet demiş her testçi için bir düğme olan pencere, sahibi en üstte. Son 24 saatte beş deneme almış biri seçilemez. Onu e-posta düzenleyicisi de kullanır.

### `ready.ts`: main'in onun hakkında bildikleri

#### `type Tester`, `type ReadyMail`
`Tester`, `{ address, own, state, left, again }` biçimindedir: `own` sahibidir; `state` `confirmed`, `invited` ya da `late` (davetin süresi doldu) olur; `left` bugün kalan denemelerdir; `again` bir davet daha gidebilir mi, onu söyler. `ReadyMail` main'in cevabıdır:

| Alan | Anlamı |
|---|---|
| `domain`, `name`, `used` | bütün bu adreslerin domain'i, bu oyunun adı ya da null, bir oyuncunun ondan e-posta alıp almadığı |
| `day`, `textsDay` | hesabın günlük e-postası ve kodun bunlardan kaçını gönderebildiği. 0 yalnızca deneme gönderir |
| `sent`, `sentHere` | son 24 saatte gidenler, bütün oyunların ve bu oyunun |
| `tests`, `testsDay` | denemeler için aynısı |
| `full` | sunucunun bütün oyunları birlikte o kadar çok gönderdi ki kodun e-postaları bekliyor |
| `stopped`, `stoppedWhy` | `texts` ya da `all`, ve `bounces`, `complaints`, `amazon` ya da `admin` |
| `testers`, `request` | denemeleri kimin aldığı ve daha fazla e-posta için son istek |
| `dollarsPerThousand` | fiyat |

#### `askReady(gameId)`, `readersOf(ready)`
`askReady`, `GET /api/mail/ready` isteğidir. Admin adresleri açmadıysa, main eskiyse ya da cevap vermiyorsa null döner. `readersOf`, sahibiyle birlikte evet demiş testçilerdir.

### `mail-accounts.module.css`: sekmenin stilleri

Üç bileşen de `own` adıyla içe aktarır. Gruplar: yuvarlak düğmeler (`add`, `save`, `actions`, `rowActions`, `remove`), etiketleri ve günün çubuğuyla adres satırları (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), mesajlar (`ok`, `note`, `problem`), pencere (`dialog`, `fields`, `ports`), Ansekai'den alınan adres için de ayrılan payıyla gün (`quota`, `wide`, `kept`, `gone`, `numbers`, `more`), testçiler (`testers`, `invite`), birini seçme listesi (`pick`, `readers`) ve arkasında domain duran alan (`suffixed`). `40rem`'de pencerenin iki sütunu tek sütun olur. Az hareket isteyen biri için çubuk kaymaz.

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
| bir oyunun kendi hesapları | Solo 1, Studio 5, Live'da plan sınırı yok, diğerleri adminin yaptığı gibi | sunucudan `most` olarak gelir, en fazla 100 |
| Ansekai'den alınan adres | oyun başına 1 | kendi hesaplarının yanında |
| @ işaretinin önündeki ad | 3 ile 32 arası harf, rakam ve tek tire | sunucu denetler |
| Ansekai'den günlük e-posta | Solo yalnızca deneme, Studio 1.000, Live 10.000, diğerleri adminin yaptığı gibi | main'den `day` olarak gelir, istek üzerine fazlası |
| testçiler | 10, her birine günde beş, hesaba 100 deneme | main sayar |
| davetler | günde 10, bir adrese günde bir | main sayar |
| `dollarsPerThousand` | 0,20 $ | main'den gelir |
| daha fazla e-postanın ne için olduğu | en fazla 1000 harf | HTML özniteliği |
| kendi hesabının denemeleri | saatte 10 | sunucu, sahibin hesabı başına sayar, düzenleyicidekilerle birlikte |

## Dikkat edilmesi gerekenler

- Kendi hesabı, deneme gitmeden hiçbir şey göndermez. Adres, sunucu, port, kullanıcı adı ya da parola değişince yeniden "Not tested yet" olur.
- Parola tek yöne gider: forma yazılır ve sunucuya gönderilir, hiçbir cevapta geri gelmez. Parolası boş bırakılan bir düzenleme kayıtlı olanı korur, yeter ki sunucu, port ve kullanıcı adı aynı kalsın.
- Sunucu, port ya da kullanıcı adı değişince parola yeniden yazılmalıdır. Parola yalnızca kaydedildiği sunucuya gider.
- `sentToday` takvim günü değil, son 24 saattir.
- Kendi hesabında günlük e-postaların son beşte biri, Ansekai'den alınan bir adreste son çeyreği oyuncuların kodlarına kalır. Kodun gönderdikleri bundan önce durur ve bekler.
- Ansekai'den alınan adresin kartının iki kaynağı vardır: oyunun satırı (`account`) ve main'in sayıları (`ready`). Bir değişiklikten sonra ikisini de yeniden isteyin, ikincisi için `lookAgain` vardır.
- Ansekai'den alınan bir adresin günü hesabın bütün oyunlarını sayar. Hiçbir şey göndermemiş bir oyun dolu bir günle karşılaşabilir.
- Eski sürümdeki bir sunucuda `kind` ve `ready` yoktur. Buradaki her şey onlar olmadan da çalışmalıdır, güncellemeyi önce panel alır.
- Kodun Ansekai'den alınan bir adresten gönderdikleri yalnızca e-postasını Ansekai'den gelen bir kodla kanıtlamış oyunculara gider. Kendi hesabın üzerinden giden bir kod sayılmaz, üzerinden gittiği sunucu onu okuyabilir.
- `change` bütün sayfanın yerine cevabı koyar. Tek bir adresin kopyasını başka bir durumda tutmayın; `form` bilerek kopyadır, çünkü üzerine yazılmaktadır.
- Satır, adres yeniden kaydedilene kadar son denemenin durumunu gösterir, liste daha yeni bir şey söylese bile.

## Nasıl değiştirilir

1. **Adrese alan eklemek.** `Account`, `Form` ve `empty`'ye ekleyin, pencereye bir girdi koyun ve `backend/src/game_mail/routes.cpp` içindeki `save`'de okuyun. Parolanın nereye gittiğini değiştiriyorsa `moved`'a da ekleyin.
2. **Port eklemek.** Buradaki `ports` ve `backend/src/game_mail/accounts.cpp` içindeki `kPorts`.
3. **Sunucunun yeni bir koduna metin ya da bir sağlayıcı için tahmin eklemek.** İkisi de `../mail/words.ts` içindedir, Ansekai'den alınan bir adres için `readyErrors` ve `testErrors`'ta.
4. Her değişiklikten sonra `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
