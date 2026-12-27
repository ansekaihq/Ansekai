# frontend-dashboard-game-mail, bölüm 1: adresler, şablonlar ve kodların görünümü

## Bu bölüm nedir

Ansekai, web paneli olan bir oyun backend'idir. Bu bölüm bir oyunun Mail sayfasının ilk ekranıdır, adresi `/dashboard/games/<gameId>/mail`. Dosyalar `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail` içindedir.

Ekranda üç kart vardır:

1. **Addresses**: oyunun e-posta gönderdiği hesaplar. Oyunun sahibi bir sağlayıcıdaki hesabını bağlar, deneme gönderir ve günün nasıl geçtiğini görür.
2. **Templates**: oyunun kodunun gönderebileceği e-postalar, her birinin bir adı vardır. Arkalarındaki tasarım ekranı [bölüm 2'dedir](part-2.md).
3. **Mails with codes**: unutulan parola, e-postayı kanıtlama ve değiştirme için gönderilen e-postaların rengi ve logosu. Metinleri sunucunundur.

E-postalar oyunun sahibinin hesabından çıkar. Ansekai bunların hiçbirini kendi e-posta sunucusundan göndermez.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/mail                    (page.tsx, sunucu bileşeni)
   getGame(G)  -> bulunamadı mı? redirect /dashboard
   |-- MailAccounts   (istemci)
   |     GET  /api/game/mail?id=G            -> { accounts, most, testTo }
   |     Save    -> POST /api/game/mail/save    -> yine aynı cevap
   |     Remove  -> POST /api/game/mail/delete  -> yine aynı cevap
   |     Main    -> POST /api/game/mail/main    -> yine aynı cevap
   |     Test    -> POST /api/game/mail/test    -> { test }
   |                GET  /api/game/mail/test?id=G&test=N   "waiting" bitene kadar her 700 ms
   |                GET  /api/game/mail?id=G
   '-- MailTemplates  (istemci)
         GET  /api/game/mail/templates?id=G  -> { templates, look, reach }
         Delete  -> POST /api/game/mail/template/delete -> yine aynı cevap
         '-- MailLook (istemci), start = look
               POST /api/game/mail/preview  { gameId, look }   değişiklikten 300 ms sonra
               POST /api/game/mail/image    { gameId, data }   -> { image }
               POST /api/game/mail/look     { gameId, accent, logo }
```

Boş bir sayfadan çalışan bir e-postaya:

1. Oyunun sahibi "Connect an address" düğmesine basar; adresi, e-posta sunucusunu, kullanıcı adını, parolayı ve sağlayıcının günde kaç e-posta aldığını yazar.
2. Oyunun ilk adresi kendiliğinden ana adres olur. Etiketi "Not tested yet"tir ve hiçbir şey göndermez.
3. "Send a test", sahibin Ansekai hesabının e-postasına bir deneme gönderir. E-posta sunucusu onu aldıysa adres "Works" olur ve oyun ondan gönderebilir. Almadıysa satır hangi adımda durduğunu söyler.
4. Bundan sonra oyuncular kod isteyebilir, kod ve Kumi de şablonları gönderebilir.

## Dosyalar

### `page.tsx`: Mail'in sunucu sayfası

#### `metadata`
Başlık "Mail · Ansekai".

#### `Mail({ params })` (özel async sunucu bileşeni)
`gameId` için `params`'ı bekler ve `getGame` çağırır. Oyun yoksa `/dashboard`'a yönlendirir. Sonra başlığı, "Connect your own mail account and <oyunun adı> writes to its players from your address." alt başlığını, `MailAccounts` ve `MailTemplates` bileşenlerini çizer. Mail'in ayar çarkı yoktur, çünkü hiçbir oyun istemcisi onu modül olarak çağırmaz.

#### `MailPage({ params })` (varsayılan export)
`Mail`'i `<Suspense fallback={null}>` içine sarar.

### `mail-accounts.tsx`: bağlı adresler

Bir istemci bileşenidir. Addresses kartını, adres bağlama ve düzenleme penceresini ve silmeden önceki soruyu içerir.

#### `type Account`
Sunucunun gönderdiği haliyle tek bir adres. İçinde parola yoktur.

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

Çizdiği: boş liste, dolu plan ya da yeri olan liste için ayrı ipucu metniyle kart; adres başına bir `Row`; oyuncuların göreceği adres, gönderen adı, e-posta sunucusu, port (`Segmented`), kullanıcı adı, parola ve günlük e-posta sayısı alanlarıyla pencere; silmeden önce, adresle birlikte kaç bekleyen e-postanın gideceğini söyleyen `ConfirmDialog`. Sunucu alanından çıkınca günlük sayı hâlâ boşsa oraya bir tahmin yazılır (`guessPerDay`).

#### `Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove })` (özel)
Tek bir adres. Etiket sırasıyla şunlardan birini söyler: "Your plan has no room for it" (`overPlan`), "Waits" (dinleniyor), "Works" (denendi) ya da "Not tested yet". Kodları gönderen adresin ikinci bir etiketi vardır. Bir çubuk `perDay` içinden `sentToday`'i gösterir. Altında denemenin sonucu, o yoksa adresin son sorunu (`stageText`) durur. Düğmeler: "Send a test" (hiç denenmediyse koyu olan budur), "Edit", "Send the codes from here" (ana adreste yoktur) ve "Remove".

### `words.ts`: sunucunun kodları ne demek

E-posta sunucusunun kendi metni panele hiç gelmez. Sunucu, adımın adını ve cevaptaki üç rakamı gönderir; bu dosya onları sahibin bir şey yapabileceği bir söze çevirir.

#### `saveErrors`
Reddedilen kaydın metinleri: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `password_needed`, `address_taken`, `address_of_site`, `too_many_accounts`, `account_not_found`, `no_key_file`, `too_many_requests`, `region_updating`.

#### `stages` (özel) ve `stageText(stage, code)`
`stages`, bir e-postanın durabileceği her adım için bir cümle tutar:

| Aşama | Nerede durdu |
|---|---|
| `connect` | e-posta sunucusu cevap vermedi |
| `blocked` | ad özel bir adrese çıkıyor |
| `secure` | şifreli bağlantı kurulamadı |
| `certificate` | sertifika başka bir sunucu adına ait |
| `login`, `no_login` | giriş reddedildi ya da sunucu bildiğimiz bir giriş sunmuyor (PLAIN ya da LOGIN) |
| `sender`, `recipient` | gönderen ya da alıcı reddedildi |
| `data`, `text` | sunucu şu anda e-posta almıyor ya da bunu reddetti |
| `day_is_full` | sağlayıcı bugünlük yeter diyor |
| `unsure` | sunucu e-postayı aldı ve hiç cevap vermedi |
| `password` | kayıtlı parola artık açılamıyor, yeniden yazılmalı |
| `written` | e-posta oluşturulamadı |
| `late` | çok uzun sürdü |

`stageText` cümleyi döndürür, üç rakam varsa arkasına "It said 535." ekler. Cümlesi olmayan bir aşama "The mail didn't go out." verir.

#### `guessPerDay(host)`
Birkaç sağlayıcının sade hesaplarının günde ne kadar aldığı: `smtp.gmail.com` için 500, `brevo.com` ya da `sendinblue.com` ile biten adlar için 300, `resend.com` için 100, diğerleri için null. Yalnızca boş alanı doldurur, sahibi başka bir sayı yazabilir.

### `mail-templates.tsx`: şablon listesi

#### `MailTemplates({ gameId })`
Durum: `page` (yüklenene kadar null), `removing`, `pending`, `error`. Yükleme effect'i `GET /api/game/mail/templates?id=` ister. Cevap gelene kadar bileşen hiçbir şey çizmez; sayfa yüklenmiyorsa üstteki kart bunu zaten söyler.

- `remove(template)`: `/api/game/mail/template/delete`'e POST eder, cevap listenin son halidir. Hatalar `templateErrors`'tan geçer.

Çizdiği: `/mail/new` bağlantısıyla Templates kartı; oyunun e-postası olan oyuncularından kaçının bu e-postaları alabileceğini söyleyen bir satır (`reach.players` içinden `reach.verified`); her şablon için rengi, adı, konusu, ne zaman değiştiği ve kaç oyuncunun kapattığıyla, tasarım ekranına giden bir satır ve önce soran bir Delete düğmesi. Kartın altında, cevaptaki görünümle `MailLook` durur.

### `mail-look.tsx`: kod taşıyan e-postaların görünümü

#### `previewAfter`
300 ms: önizleme son değişiklikten bu kadar sonra istenir.

#### `MailLook({ gameId, start })`
Durum: `saved` ve `look` (ikisi de `{ accent, logo }`), `html`, `pending`, `error`. `changed` ikisini karşılaştırır, değişiklik yoksa Save düğmesi kapalıdır.

- Önizleme effect'i: `look` değiştikten 300 ms sonra `{ gameId, look }` ile `/api/game/mail/preview`'e POST eder ve HTML'i `framed`'den geçirir. Yeni bir değişiklik önceki isteği bitirir. Önizlemedeki e-posta örnek bir kod taşır.
- `send(route, body)`: `look` ya da `image`'e POST eder, reddi söze çevirir, cevabı ya da null döndürür.
- `pick(file)`: resimden en fazla 480 piksel genişliğinde bir PNG yapar, `image`'e gönderir ve aldığı id'yi `look`'a koyar. Tarayıcının resim olarak okuyamadığı bir dosya bir metin gösterir.
- `save()`: rengi ve logoyu `look`'a gönderir.

Çizdiği: bir renk alanı, logo seçme düğmesi, logosuz devam etme düğmesi ve `<iframe>` içinde önizleme.

### `templates.ts`: şablon nelerden oluşur

İki ekranın da kullandığı, React'sız düz bir modül.

#### Türler
- `PartType`: `heading`, `text`, `button`, `code`, `image`, `line`, `space`. `Part`, `{ type, text?, url?, image? }` biçimindedir: `text` düğmenin yazısı, resimde ise resmin ne gösterdiğidir; `image` bir resmin id'sidir.
- `ParameterKind`: `text` (kod yazdı), `player` (bir oyuncu yazdı), `link` (bir adresin sonu). `Parameter`, `{ name, kind, sample, most }` biçimindedir: `sample` önizlemede durur, `most` değerin en fazla kaç harf olabileceğidir.
- `Content` şablonun tamamıdır: `subject`, `accent`, `background`, `language` (`en` ya da `tr`, sunucunun yazdığı son satırlar için), `parameters`, `parts`. `Template` buna `id`, `name` ve `version` ekler.
- `Listed` listenin bir satırıdır, `parameters` alanı virgülle birleştirilmiş adlardır. `Look`, `{ accent, logo }`. `TemplatesPage`, `GET /api/game/mail/templates` cevabıdır.

#### `guard` (özel) ve `framed(html)`
`framed`, HTML çerçeveye girmeden önce başına bir Content Security Policy koyar: betik yok, istek yok, yalnızca HTML'in içindeki resimler ve kendi stilleri. Çerçeve `sandbox=""` olduğu için bağlantılar hiçbir yere açılmaz. Sunucu HTML'i zaten kontrol edilmiş parçalardan yazmıştır, çerçeve ikinci kilittir.

#### `partNames`, `kindNames`
Parçaların ve parametre türlerinin sayfadaki adları, örneğin `code` "Code box", `player` ise "Typed by a player" olarak görünür.

#### `templateErrors`
Şablon route'larının kodları için metinler, `invalid_name` ve `name_taken`'dan `mail_too_large` ve `too_many_templates`'e kadar. Tasarım ekranı ve liste aynı metinleri kullanır.

#### `starters`
Başlanacak üç şablon: `gift` (adı `gift-code`, parametreleri `player` ve `code`), `ban` (adı `account-notice`, parametreleri `player`, `reason` ve `until`) ve `empty`. Özel sabitler `look` ve `player`, ortak renkleri ve ilk parametreyi tutar.

### `picture.ts`: her resimden küçük bir PNG

#### `mostBytes`, `widest`
195.000 bayt ve 1000 piksel. Sunucu bir resim için 200 KB alır.

#### `pictureOf(file, most = widest)`
Dosyayı `createImageBitmap` ile okur, bir canvas'a çizer ve PNG yapar. Sonuç çok büyükse ya da yüksekliği 1200 pikseli geçiyorsa genişliğin yüzde 80'iyle yeniden dener, en fazla 12 kez ve 16 pikselin altına inmeden. Baytları base64 olarak döndürür. Dosya resim değilse ya da yeterince küçülmüyorsa hata fırlatır. Her e-posta resimlerini kendi içinde taşır, bu yüzden küçük olmaları gerekir.

### `mail.module.css`: ilk ekranın stilleri

`own` adıyla içe aktarılır. Gruplar: yuvarlak düğmeler (`add`, `save`, `actions`, `rowActions`, `remove`, `drop`, `file`), etiketleri ve günün çubuğuyla adres satırları (`list`, `account`, `head`, `who`, `tags`, `day`, `bar`), mesajlar (`ok`, `note`, `problem`), pencere (`dialog`, `fields`, `ports`), şablon listesi (`templates`, `when`, `reach`) ve kodların görünümü (`codeLook`, `codeFields`). `40rem`'de iki sütun tek sütun olur. Az hareket isteyen biri için çubuk kaymaz.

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
| `previewAfter` (mail-look) | 300 ms | değişiklikten sonraki bekleme |
| logo | 480 piksel genişlik | `pick` |
| `mostBytes` / `widest` | 195.000 bayt / 1000 piksel | `pictureOf` |
| bir oyunun adresleri | Solo 1, Studio 5, Live'da plan sınırı yok | sunucudan `most` olarak gelir, en fazla 100 |
| denemeler | saatte 10 | sunucu, sahibin hesabı başına sayar |

## Dikkat edilecek yerler

- Bir adres, deneme gitmeden hiçbir şey göndermez. Adres, sunucu, port, kullanıcı adı ya da parola değişince yeniden "Not tested yet" olur.
- Sunucu, port ya da kullanıcı adı değişince parola yeniden yazılmalıdır. Parola yalnızca kaydedildiği sunucuya gider.
- `sentToday` takvim günü değil, son 24 saattir.
- Günlük e-postaların son beşte biri oyuncuların kodlarına kalır. Kodun gönderdikleri bundan önce durur ve bekler.
- `change` bütün sayfanın yerine cevabı koyar. Tek bir adresin kopyasını başka bir durumda tutmayın; `form` bilerek kopyadır, çünkü üzerine yazılmaktadır.
- Satır, adres yeniden kaydedilene kadar son denemenin durumunu gösterir, liste daha yeni bir şey söylese bile.
- Çerçeveye giren her HTML'i `framed`'den geçirin ve çerçevede `sandbox=""` kalsın.
- `MailLook`, `start`'ı bir kez okur. Liste geldiğinde bağlandığı için kayıtlı görünümle başlar.

## Nasıl değiştirilir

1. **Sunucunun yeni bir koduna metin eklemek.** Reddedilen kayıt `words.ts` içindeki `saveErrors`'a, bir e-postanın durabileceği adım aynı dosyadaki `stages`'e, şablon route'unun kodu `templates.ts` içindeki `templateErrors`'a girer. Metni olmayan kod genel bir metin alır.
2. **Adrese alan eklemek.** `Account`, `Form` ve `empty`'ye ekleyin, pencereye bir girdi koyun ve `backend/src/game_mail/routes.cpp` içindeki `save`'de okuyun. Parolanın nereye gittiğini değiştiriyorsa `moved`'a da ekleyin.
3. **Bir sağlayıcı için tahmin eklemek.** `guessPerDay` içine bir satır.
4. **Port eklemek.** Buradaki `ports` ve `backend/src/game_mail/accounts.cpp` içindeki `kPorts`.
5. **Başlangıç şablonu eklemek.** `starters` içine, sunucunun kabul ettiği bir adla (küçük harf, rakam ve tire) bir girdi. Metinlerindeki her parametre `parameters` içinde de olmalıdır.
6. Her değişiklikten sonra `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
