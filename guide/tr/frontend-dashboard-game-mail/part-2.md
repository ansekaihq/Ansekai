# frontend-dashboard-game-mail, bölüm 2: şablonun tasarım ekranı

## Bu bölüm nedir

`/dashboard/games/<gameId>/mail/<templateId>` ekranı, klasörü `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail/[templateId]`. Bir e-posta burada kurulur. Solda adı, konusu, parçaları, parametreleri ve renkleri, sağda e-postanın oyuncuya gittiği hali durur, bilgisayar ya da telefon için. Kimlik yerine `new` yazıyorsa ekran henüz kaydedilmemiş bir şablonla başlar.

Şablon, düz metinli bilinen parçaların listesidir. Kimse HTML yazmaz: sunucu her alanı kontrol eder ve HTML'i hem önizleme hem e-posta için aynı kodla kendisi yazar.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/mail/T            (page.tsx, sunucu bileşeni)
   getGame(G) -> bulunamadı mı? redirect /dashboard
   '-- Designer gameId templateId    (istemci)
         T = "new": taslak ilk başlangıç şablonudur
         değilse GET /api/game/mail/template?id=G&template=T -> { template }
         GET /api/game/mail?id=G    -> adresler, deneme için
         yazma -> draft -> 350 ms yazmadan
               -> POST /api/game/mail/preview { gameId, content } -> { subject, html }
                  oldu: çerçeve gösterir ; reddedildi: kodun metni çerçevenin üstünde durur
         Save   -> POST /api/game/mail/template/save { gameId, templateId, name, content } -> { template }
         Send it to me -> kaydeder, sonra POST /api/game/mail/test { gameId, accountId, templateId, language }
                       -> her 700 ms GET /api/game/mail/test?id=G&test=N
         bir resim -> POST /api/game/mail/image { gameId, data } -> { image }
```

İçeriği değişen şablon kaydedilince yeni bir sürüm alır. Zaten bekleyen bir e-posta yazıldığı sürümü korur.

## Dosyalar

### `page.tsx`: tasarım ekranının sunucu sayfası

#### `metadata`
Başlık "Mail template · Ansekai".

#### `Template({ params })` (özel async sunucu bileşeni)
`gameId` ve `templateId` için `params`'ı bekler ve `getGame` çağırır, oyun yoksa `/dashboard`'a yönlendirir. Mail sayfasına dönen bir bağlantı ve `Designer` çizer. Şablonun var olup olmadığını tasarım ekranı kendisi sorar.

#### `TemplatePage({ params })` (varsayılan export)
`Template`'i `<Suspense fallback={null}>` içine sarar.

### `designer.tsx`: tasarım ekranı

Bir istemci bileşenidir.

#### `type Shown`, `type Keyed`, `type Draft` (özel)
`Shown` önizlemenin gösterdiğidir: `subject` ve `html`. `Keyed` bir parçaya ya da parametreye `key` sayısını ekler. `Draft`, parçaları ve parametreleri numaralı bir `Content`'tir; böylece diğerleri yer değiştirirken satır kendi girdisini korur.

#### `typesOfParts`, `previewAfter`, `lastKey`
`partNames` sırasıyla parça türleri, önizleme istenmeden önce yazmadan geçen 350 ms ve verilen son anahtar numarası.

#### `keyed(item)`, `draftOf(content)`, `contentOf(draft)`
`keyed` bir öğeye sıradaki anahtarı verir. `draftOf` şablonu taslağa çevirir. `contentOf` anahtarları yeniden çıkarır, sunucuya giden budur.

#### `Designer({ gameId, templateId })`
Durum: `saved` (sunucudaki haliyle şablon, yenisinde null), `name`, `draft` (yüklenene kadar null), `accounts`, `shown`, `wrong` (önizlemenin taslak hakkında söylediği), `error`, `note`, `pending`, `phone` (`desk` ya da `phone`). `field` ref'i imlecin en son durduğu metin girdisidir, basılan parametre oraya girer.

- Yükleme effect'i: oyunun adreslerini, şablon yeni değilse şablonu da ister. Şablon silinmişse ya da sunucu cevap vermiyorsa tasarım ekranının yerinde bir metin görünür.
- Önizleme effect'i: taslağın son değişikliğinden 350 ms sonra `/api/game/mail/preview`'e POST eder. Yeni bir değişiklik önceki isteği bitirir. Sunucu taslağı reddederse metni `wrong`'a yazılır ve son iyi önizleme kalır.
- `set(change)`, `setPart(key, change)`, `setParameter(key, change)`: taslağı, bir parçayı ya da bir parametreyi değiştirir. `set` ayrıca notu kaldırır.
- `move(index, by)`: bir parçayı çıkarır ve bir yukarıya ya da bir aşağıya koyar.
- `insert(parameter)`: `{name}`'i imlecin son durduğu yere koyar. Bunu `document.execCommand("insertText")` ile yapar, böylece tarayıcının geri alması çalışır. Daha hiçbir alana girilmediyse önce bir metne tıklanmasını ister.
- `save()`: adı ve içeriği POST eder, id'yi ya da null döndürür. Yeni bir şablonun ilk kaydı tarayıcıda yalnızca adresi `history.replaceState` ile değiştirir: gerçek bir geçiş, denemenin ortasında sayfayı baştan başlatırdı. Not, bekleyen e-postaların sürümünü koruduğunu söyler.
- `test()`: ana adresi, yoksa ilkini alır, şablonu kaydeder ve örnek değerleriyle sahibin e-postasına gönderir. Sonra 700 ms'de bir, en fazla 180 kez, ona ne olduğunu sorar. Ret `stageText` ile söze çevrilir. Daha uzun sürerse not, hâlâ yolda olduğunu söyler.
- `pick(key, file)`: `pictureOf` ile bir PNG yapar, `/api/game/mail/image`'e gönderir ve id'yi parçaya koyar.
- `remember(event)`: odağı alan girdiyi `field`'da tutar.
- `chips`: adı olan parametreler.

Solda çizdikleri:

1. Başlangıç şablonları, yalnızca hiç kaydedilmemiş bir şablonda. Birine basmak adı ve taslağı değiştirir.
2. Ad ve konu. Ad küçük harf, rakam ve tire alır, yazarken başka her işaret tireye döner. Altlarında parametreler düğme olarak durur; `onMouseDown` imleci metinde tutar.
3. Content: her parça adıyla, yukarı ve aşağı taşıma ve silme düğmeleriyle ve alanlarıyla. Metnin büyük, başlığın, düğmenin ve kod kutusunun küçük bir alanı vardır; düğmede ayrıca adresi, resimde bir dosya düğmesi ve göremeyenler için bir metin bulunur. Çizginin ve boşluğun alanı yoktur. "Add" her tür için bir düğme taşır.
4. Parameters: ad, değerin nereden geldiği (`kindNames` ile `Select`) ve bir örnek. Yeni eklenen, kodun yazdığı en fazla 2000 harflik bir metindir.
5. Look: düğmelerin rengi, arka plan ve son satırların dili.

Sağda: bilgisayar ve telefon arasında geçiş, "Send it to me" (adres yoksa kapalı), "Save", hatalar ve notlar için bir satır, konu ve altında e-postayı taşıyan `<iframe>`.

#### `Icon({ path })` (özel)
Oklar ve çarpılar için küçük bir çizgi simgesi.

### `designer.module.css`: tasarım ekranının stilleri

`own` adıyla içe aktarılır. `designer` iki sütunlu ızgaradır, `side` düzenleyici kayarken görünürde kalır. `starters`, `chips`, `addRow`, `parts`, `partHead`, `parameters` ve `look` düzenleyicinin, `bar`, `note`, `problem`, `window` ve `subject` önizlemenindir. `window` telefon için daralır. `68rem`'in altında önizleme düzenleyicinin altına geçer. Az hareket isteyen biri için genişlik birden değişir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `previewAfter` | 350 ms | yazmadan geçen bekleme |
| deneme | 700 ms arayla 180 soru | sayfanın ne kadar izlediği |
| ad | en fazla 40 işaret, küçük harf, rakam ve tire | sunucu tireyle başlayan adı reddeder |
| konu, başlık | en fazla 150 harf | |
| metin parçası | en fazla 5000 harf | |
| düğmenin yazısı | en fazla 60 harf | |
| düğmenin adresi | en fazla 500 harf, `https` | yalnızca `link` türünden parametreler, alan adından sonra |
| kod kutusu | en fazla 100 harf | |
| resmin metni | en fazla 150 harf | |
| parçalar | 30 | |
| parametreler | 20, adı en fazla 40 işaret | küçük harf, rakam ve `_`, önce bir harf |
| yeni bir parametrenin değeri | en fazla 2000 harf | `most`; bir e-postanın değerleri birlikte 16 KB'tır |
| bir e-postanın resimleri | 3, birlikte 300 KB | sunucu kontrol eder |
| bir oyunun şablonları | 50 | sunucu kontrol eder |
| e-postanın HTML'i | 95 KB | `mail_too_large`, e-posta uygulamaları daha uzun olanın sonunu gizler |

## Dikkat edilecek yerler

- `contentOf`, sunucunun bilmediği her şeyi çıkarmalıdır. Adını tanımadığı tek bir alan bütün şablonu geçersiz yapar.
- Parçalar ve parametreler sıralarını değil `key` numaralarını kullanır. Sıra kullanılsaydı imleç, taşımadan sonra başka bir parçaya atlardı.
- Bir başlangıç şablonuna basmak yazılanları atar. Düğmeler ilk kayıttan sonra kaybolur.
- `save` reddedilirse null döndürür ve `test` orada durur. Deneme her zaman kayıtlı olanı gönderir, taslağı asla.
- Parametrenin türü, değerinin ne yapabileceğine karar verir. `player` değeri bağlantıya dönüşemez, düğmenin adresinde yalnızca `link` değeri durabilir ve orada yanlış bir tür `invalid_url` verir.
- Seçilip hiçbir şablonla kaydedilmeyen resmi sunucu bir gün sonra siler.
- Şablonun adını değiştirmek eski adla gönderen kodu bozar, o kod bundan sonra `unknown_template` alır.
- E-postanın altındaki son satırları (neden geldiği ve e-postaları kapatan iki bağlantı) sunucu yazar, buradan çıkarılamazlar.

## Nasıl değiştirilir

1. **Parça türü eklemek.** `../templates.ts` içindeki `PartType` ve `partNames`'e ekleyin, alanlarını buradaki parça listesine koyun, sonra sunucuda `backend/include/ansekai/game_mail/template.hpp` içindeki `Part::Type`'a ve `backend/src/game_mail/template.cpp` içindeki `kTypes`, `read_template` ve `write_template`'e ekleyin.
2. **Parametre türü eklemek.** `../templates.ts` içindeki `ParameterKind` ve `kindNames`, sunucuda da `ParameterKind` ve `kKinds`; değerinin nerede durabileceğine dair bir kuralla birlikte.
3. **Sınır değiştirmek.** Buradaki `maxLength` ya da sayı ve `template.cpp`'nin başındaki sabit. Metni `templateErrors` içindedir.
4. **Son satırlar için dil eklemek.** Buradaki `Segmented`'e ve `Content["language"]`'a bir seçenek, metinler ise `write_template` içine.
5. **Çerçevenin yapabildiklerini değiştirmek.** Yalnızca `../templates.ts` içindeki `guard` ve çerçevenin `sandbox`'ı. İkisini de kapalı tutun.
