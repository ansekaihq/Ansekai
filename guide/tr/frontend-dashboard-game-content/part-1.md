# frontend-dashboard-game-content — bölüm 1: Content sayfası (metinler, diller, uzak ayar)

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Ansekai'de "oyun" (game), platforma kaydedilmiş oyunlarınızdan biridir. Web paneli ("dashboard", `Ansekai/frontend` içindeki bir Next.js uygulaması), bir oyunun her özelliği için ayrı bir sayfa sunar. Bu bölüm, bir oyunun **Content** sayfasıdır; adresi `/dashboard/games/<gameId>/content`.

Content sayfası, oyun sahibinin yeni bir oyun sürümü (build) yayınlamadan iki şeyi düzenlemesini sağlar:

1. **Texts (metinler)**: anahtarı olan (örneğin `menu.play`) ve her dil için ayrı değeri bulunan yazılar (`en`, `tr`, `pt-BR`...). Bu, yerelleştirmedir (localization).
2. **Config (ayar)**: anahtarı, türü (`bool`, `int`, `float`, `string`, `json`) ve değeri olan uzak ayarlar (örneğin `shop.gem_price` = 100). Oyun bunları açılışta okur, kodda bir yedek (fallback) değeri vardır.

Düzenlemeler bir **taslağa (draft)** gider. Sahip **Publish** düğmesine basana kadar hiçbir şey oyunculara ulaşmaz. Her yayın, numaralı bir **sürüm (version)** oluşturur (1, 2, 3...). Sürümlerden biri **canlıdır (live)**. Oyuncular bir sonraki açılışlarında canlı sürümü alır. Eski bir sürümü yeniden canlı yapabilir (rollback) ya da canlı olmayan bir sürümü silebilirsiniz.

Klasörde üç dosya vardır: `page.tsx` (oyunu yükleyen ve başlığı gösteren sunucu sayfası), `content-editor.tsx` (tüm etkileşimli düzenleyici, bir istemci bileşeni) ve `content.module.css` (stiller; bu parça için verilen dosyalar arasında değildi, bu yüzden aşağıda yalnızca kullanımı belirtilir). Düzenleyici hiçbir şeyi kendisi saklamaz. Her değişiklik `/api/game/content/...` yolları üzerinden backend'e gönderilir ve backend tüm taslağı yeniden yanıt olarak döndürür. (Backend işleyici kodu bu modülde değildir; `next.config.ts`, `/api/:path*` isteklerini backend adresine yönlendirir (rewrite). Bu yüzden doğrulama ayrıntıları başka yerdedir. Burada bilinen tek gerçekler, hata metinlerinde görünen sınırlardır.)

## Baştan sona nasıl çalışır

```
browser opens /dashboard/games/<id>/content
   |
   v
page.tsx  ContentPage -> <Suspense> -> Content (server)
   |  getGame(gameId)  -> not found? redirect /dashboard
   |  renders title, ModuleSettings (if game.modules.content), subtitle
   v
<ContentEditor gameId>   (client, "use client")
   |  useEffect: GET /api/game/content?id=<gameId>  -> Draft
   v
user edits ---> send(route, body) = POST /api/game/content/<route>
                 routes: save | publish | rollback | versions/delete
                 body always has gameId + the change
                 answer = the whole Draft  -> setDraft(answer)
   on error: answer.error code -> friendly text from `errors`
```

Ekranın gösterdiği her şey (çeviri yüzdesi, eksik sayıları, tablo, sürüm listesi) her render'da `draft` durumundan (state) hesaplanır. Verinin yerel bir kopyası yoktur; tek istisna, bir kişinin tek bir hücreye yazmakta olduğu metindir.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/content/page.tsx` — düzenleyiciyi saran sunucu sayfası

Bu bir React sunucu bileşeni (server component) sayfasıdır. Tarayıcı başlığını belirler, oyunu yükler, başlığı ve alt başlığı gösterir ve düzenleyiciyi yerleştirir. Yalnızca Next.js yönlendirmesi tarafından kullanılır (`ContentEditor` import'u yalnızca burada kullanılır, grep ile doğrulandı).

#### `metadata`
Next.js `Metadata` nesnesi: başlık `Content · Ansekai`. Next.js bunu sayfanın head bölümüne koyar.

#### `Content({ params })` (async, private)
`params` alır; bu, `gameId` içeren bir promise'tir. Onu bekler (await), sonra `@/lib/auth` içinden `getGame(gameId)` çağırır (giriş yapmış kullanıcının oyununu yükler). Oyun yoksa `redirect("/dashboard")` çağırır. Aksi halde şunları render eder:
- `<h1>Content</h1> ` içeren bir başlık satırı ve yalnızca `game.modules.content` varsa bir `ModuleSettings` bileşeni (`../module-settings` içinden). Bu bileşene `gameId`, `module="content"`, modül ayarı ve `webSdk` verilir (`game.sdks` içinde `"web"` varsa true). Bu, content modülünün küçük ayar kontrolüdür.
- Bir alt başlık: "Texts in every language and remote config of <game name>. Players get a publish at their next start, without a new build."
- `<ContentEditor gameId={game.id} />`.
Oyunu okumak sunucu tarafında bir veri çekmedir; hiçbir durum değişmez.

#### `ContentPage({ params })` (default export)
Next.js'in çağırdığı sayfadır. `PageProps<"/dashboard/games/[gameId]/content">` alır ve `Content` bileşenini `<Suspense fallback={null}>` içine sarar; böylece asenkron iş sürerken sayfa iskeleti gösterilebilir (yedek olarak hiçbir şey gösterilmez).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/content/content-editor.tsx` — tüm düzenleyici arayüzü

Bir istemci bileşenidir (`"use client"`). `ConfirmDialog` ve `Select` arayüz parçalarını, `@/lib/format` içinden `timeAgo` işlevini (ISO tarihini "3 hours ago" biçimine çevirir), ortak stiller olan `../game.module.css` dosyasını (`styles` adıyla) ve kendi `content.module.css` dosyasını (`own` adıyla) import eder. Kullanılan terimler: "draft" = sunucudaki düzenlenebilir kopya; "live" = oyuncuların aldığı sürüm.

#### Tür `ConfigType`
`"bool" | "int" | "float" | "string" | "json"`. Ayar değerinin beş türü.

#### Tür `Draft`
Backend'in döndürdüğü veri:
- `languages`: oyundaki dil kodlarının listesi.
- `defaultLanguage`: yedek (fallback) dil.
- `liveVersion`: canlı sürümün numarası (tanımlı, ama bu dosya canlı durumu bunun yerine `versions[].live` alanından okur; backend'in bunu her zaman doldurup doldurmadığı belirsiz).
- `changed`: taslak, canlı olandan farklıysa true.
- `texts`: `{ key, values }` listesi; `values`, dil kodunu metne eşler.
- `config`: `{ key, type, value }` listesi.
- `versions`: `{ version, texts (sayı), config (sayı), createdAt, live }` listesi.

#### Tür `Patch`
Bir `save` isteğinin gövdesi; tüm parçalar isteğe bağlıdır:
- `texts`: anahtar -> (dil -> metin eşlemesi, ya da o dilin metnini silmek için `null`) ya da tüm anahtarı silmek için `null`.
- `config`: anahtar -> `{ type, value }` ya da silmek için `null`.
- `languages`: yeni dil listesinin tamamı.
- `defaultLanguage`: yeni varsayılan dil.

#### `typeOptions`
Tür açılır listesi için liste: beş `ConfigType` adı, her biri kendi etiketiyle.

#### `languagePattern`
Regex `^[a-z]{2,3}(-[A-Za-z0-9]{2,8})*$`. `en`, `tr`, `pt-BR`, `zh-Hans` kodlarını kabul eder. Dil eklerken ve bir CSV başlığını kontrol ederken kullanılır.

#### `keyPattern`
Regex `^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$`. Anahtar bir harf ya da rakamla başlar, ardından harf, rakam, `_`, `.`, `-` gelir; toplam en fazla 128 karakter.

#### `importRows`
`1000`. CSV içe aktarma, satırları bu büyüklükteki gruplar halinde gönderir. Yorum satırı, bir isteğin 640 KB aldığını söyler; bu yüzden büyük bir dosya bölünür.

#### `errors`
Backend hata kodlarını okunaklı İngilizce mesajlara eşleyen bir harita: `invalid_key_name`, `invalid_language`, `invalid_value`, `value_too_large`, `too_many_keys` (en fazla 5000 metin ve 500 ayar değeri), `nothing_to_publish`, `content_too_large` (bir dil için 2 MB üstü), `version_live` (canlı sürüm silinemez). `send` bunu kullanır. Bilinmeyen kodlar "Couldn't save that. Try again." mesajını verir.

#### `commonLanguages`
43 yaygın dil kodundan oluşan uzun bir liste (en, tr, de ... ur). "Dil ekle" kutusunun `<datalist>` önerilerini besler. Kutu, `languagePattern`'e uyan başka her kodu da kabul eder.

#### `shownVersions`
`5`. Kullanıcı "Show all" düğmesine basana kadar yalnızca en yeni beş sürüm görünür.

#### `configIdeas`
Boş bir ayar sekmesinde gösterilen dört başlangıç ayarı: `event.winter` (bool false), `shop.gem_price` (int 100), `match.round_seconds` (float 90), `news.message` (string ""). Tek tıklama bir tanesini kaydeder.

#### `languageName(code)`
`Intl.DisplayNames` kullanarak bir dilin İngilizce adını döndürür. Tarayıcı kodu tanımıyorsa ya da hata fırlatırsa kodun kendisini döndürür. Örnek: `languageName("tr")` "Turkish" verir. Saf (pure) bir işlevdir, yan etkisi yoktur. Dil çiplerinde (chip), datalist'te ve tablo başlıklarında kullanılır.

#### `parseCsv(text)`
Hücre satırları döndüren küçük bir CSV okuyucusu. Elektronik tablo tarzı tırnakları anlar: `"..."` içindeki bir hücre virgül ve satır sonu içerebilir, tırnak içindeki `""` ise tek bir tırnak demektir. Satır sonları `\n`, `\r` veya `\r\n` olabilir. Döngüden sonra artakalan son hücreyi/satırı boşaltır (flush). Sonunda tüm hücreleri boş olan satırları atar. Ayırıcı yalnızca `,` karakteridir (noktalı virgül yok). Örnek: `key,en,tr\nmenu.play,Play,Oyna` üç hücrelik iki satır verir. `importCsv` tarafından çağrılır.

#### `csvCell(value)`
Çıktı için tek bir hücre yazar: metinde tırnak, virgül veya satır sonu varsa onu tırnak içine alır ve içerideki tırnakları ikiler. Aksi halde olduğu gibi döndürür. `exportCsv` ve `sampleCsv` tarafından kullanılır.

#### `shownValue(type, value)`
Bir ayar girdisinde ne gösterileceğini belirler: `string` için düz metin, diğerleri için `JSON.stringify(value)` (yani `true`, `100`, `{"a":1}`).

#### `readValue(type, text)`
Tersi: yazılan metni türlü bir değere çevirir, uymuyorsa `undefined` döndürür.
- `string`: metin olduğu gibi (her zaman geçerli).
- `bool`: yalnızca tam olarak `"true"` veya `"false"`.
- `int`: trim sonrası `^-?\d+$` ile eşleşmeli, sonra `Number`.
- `float`: trim sonrası boş olmamalı ve `Number` sonlu (finite) olmalı.
- `json`: `JSON.parse`, hata olursa `undefined`.
Not: tam anlamıyla `undefined` olan bir JSON değeri var olamaz, bu yüzden `undefined` güvenle "geçersiz" anlamına gelir.

#### `TextCell({ value, missing, label, onSave })`
Bir anahtarın bir dildeki metni için düzenlenebilir tek bir metin kutusu (textarea). Yazdığınızı, `value` ile başlayan yerel durumda tutar. Odak kaybında (blur), metin `value`'dan farklıysa `onSave(text)` çağırır. Eksik bir metin ek bir CSS sınıfı ve "Missing" yer tutucusunu (placeholder) alır. Üst bileşen ona, mevcut sunucu metnine eşit bir `key` verir; böylece sunucu değeri değişince React hücreyi yeniden oluşturur ve hücre yeni değerden başlar (yorum satırı bunu söyler). Sınır durum: kaydetme başarısız olursa kutu yazılan metni korur (üst bileşen eski değerle yeniden render olur ama `key` aynı kalır, bu yüzden hücre sıfırlanmaz).

#### `ConfigRow({ item, onSave, onDelete })`
Ayar listesinin bir satırı: anahtar adı, tür açılır listesi, değer düzenleyicisi, silme düğmesi.
- Durum: `text` (yazılan değer, `shownValue` ile başlar) ve `wrong` (kırmızı işaret).
- İçerideki `save(type, typed)`: `readValue` çalıştırır; sonuç `undefined` ise `wrong` işaretlenir. Geçerliyse ve saklanandan farklıysa (tür ya da değer değişmiş, JSON metni üzerinden karşılaştırılır) `onSave(type, value)` beklenir ve kaydetme başarısız olduysa `wrong` işaretlenir. Değişiklik yoksa istek yoktur.
- Açılır listeyi değiştirmek, mevcut metinle `save(newType, text)` çağırır; yani metin `abc` iken türü `int` yapmak alanı hatalı işaretler ve hiçbir şey göndermez.
- Bir `bool` öğesi `true` ve `false` olmak üzere iki geçiş düğmesi gösterir (bir `segmented` grubu içinde, `text` buna eşitse `aria-pressed` ayarlanır); birine basmak hemen kaydeder. Diğer türler odak kaybında kaydeden bir girdi gösterir.
- Silme düğmesi (X simgesi) `onDelete` çağırır.
Üst bileşen anahtar, tür ve değerden oluşan bir `key` verir; böylece sunucu değişikliği satırı yeniden oluşturur.

#### `ContentEditor({ gameId })` (exported)
Ana bileşen. Yalnızca `page.tsx` kullanır.

Tuttuğu durum: `draft` (yüklenene kadar null), `failed`, `tab` (`texts` veya `config`), `filter` (arama metni), `newKey`, `newLanguage`, `problem` (hata metni), `busy` (uzun süren bir işlem çalışıyor), `asking` (hangi onay penceresi açık: publish, ya da bir sürümle rollback/delete), `chosen` (çevrilmekte olan dil), `everyLanguage` (tüm dil sütunlarını göster), `onlyMissing`, `allVersions`, `status` (başarı metni) ve gizli dosya girdisi için bir ref olan `file`.

**Yükleme effect'i.** Mount sırasında ve `gameId` her değiştiğinde, bir `AbortController` ile `GET /api/game/content?id=<gameId>` yapar. OK olmayan yanıt hata fırlatır; başarıda `setDraft` çağrılır. İptal dışındaki hatalar `failed` değerini ayarlar. Temizleme (cleanup) isteği iptal eder. `draft` null olduğu sürece bileşen hiçbir şey render etmez; `failed` ise "Couldn't load the content. Try again." gösterir (yeniden dene düğmesi yoktur, sayfayı yenilemek gerekir).

**`send(route, body)` (private).** `problem` değerini temizler, sonra `POST /api/game/content/<route>` ile `{ gameId, ...body }` JSON'unu gönderir. Yanıtı ayrıştırır (JSON değilse null). Yanıt OK değilse veya boşsa `problem` değerini `errors[answer.error]` ya da genel mesajdan ayarlar ve false döndürür. Başarıda taslağı yanıtla değiştirir ve true döndürür. Ağ hataları genel mesajı ve false verir. Sayfadaki her değişiklik buradan geçer. Kullanılan yollar: `save`, `publish`, `rollback`, `versions/delete`.

**`save(patch)`.** `send("save", patch)` için kısayol.

**`addKey()`.** `newKey` değerini trim eder, `keyPattern` ile kontrol eder (aksi halde geçersiz anahtar mesajını gösterir). Metinler sekmesinde `{ texts: { [key]: {} } }` kaydeder (hiç dili olmayan boş bir metin girdisi). Ayar sekmesinde `""` değerli bir `string` kaydeder. Başarıda girdiyi temizler. "Add key" formunun gönderilmesiyle çağrılır.

**`addLanguage()`.** `newLanguage` değerini trim eder, yüklenmiş bir taslak ve `languagePattern` ile eşleşme gerektirir (aksi halde geçersiz dil mesajı). `{ languages: [...draft.languages, language] }` kaydeder. Başarıda girdiyi temizler. Not: burada tekrar (duplicate) kontrolü yapmaz (belirsiz: zaten var olan bir dili backend'in reddedip reddetmediği).

**`importCsv(picked)`.** Seçilen bir CSV dosyasını okur.
1. Dosyayı `parseCsv` ile çözer; ilk satır `key,en,tr...` başlığıdır; diller, ikinci hücreden itibaren trim edilmiş başlık hücreleridir.
2. Başlık yoksa, 2'den az sütun varsa veya herhangi bir dil `languagePattern`'i geçemezse "The first row should be key and then the languages, like key,en,tr." gösterir ve durur.
3. `busy` ayarlanır, `added` (dosyada olup oyunda olmayan) diller bulunur.
4. Veri satırları üzerinde `importRows` (1000) büyüklüğünde gruplar halinde döner. Her satır için dil -> metin haritası kurar ve boş hücreleri atlar (yani boş bir hücre mevcut metni korur; içe aktarma asla silmez). Anahtar, trim edilmiş ilk hücredir. Satırlar bir `texts` yamasına (patch) yerleştirilir (aynı grupta tekrar eden bir anahtar önceki satırın üzerine yazar).
5. `save({ texts, languages? })` gönderir. Yeni dil listesi yalnızca ilk grupta (`start === 0`) gönderilir: `[...draft.languages, ...added]`.
6. İlk başarısız grupta durur. `saved`, başarılı gruplarda gönderilen anahtarları sayar.
7. Durum: "Imported N text(s)." ya da boş; `busy` false olur.
Yan etkiler: her grup için bir tane olmak üzere birkaç POST. CSV içindeki geçersiz bir anahtar backend tarafından reddedilir (o zaman tüm grup başarısız olur ve hata gösterilir); sonraki bir grup başarısız olursa kısmi içe aktarma mümkündür (öncekiler kayıtlı kalır). Başlık değeri, başlangıçta yakalanan `draft`'ı kullanır; diller yalnızca 0. grupta eklendiği için bu sorun değildir.

**`exportCsv()`.** Taslaktan bir CSV üretir: başlık `key` ve tüm diller, her metin için bir satır, eksik değerler boş. Bir Blob, `download="texts.csv"` özellikli geçici bir bağlantı oluşturur, tıklar, sonra nesne URL'sini serbest bırakır (revoke). Yalnızca tarayıcıda çalışır.

**`sampleCsv()`.** Aynı fikir, dosya adı `texts-sample.csv`; oyunun dilleri sütun olarak, iki örnek satırla: varsayılan dilde `menu.play` = "Play" ve `shop.buy` = "Buy for {price}", diğer dillerde boş. Boş metinler ekranında "Download a sample" olarak gösterilir. `{price}`, yer tutucuların metnin sıradan bir parçası olduğunu gösterir (oyunun bunlarla ne yaptığı bu dosyada yoktur).

**`publish()`.** `busy` ayarlar, status'u temizler, `send("publish", {})` çağırır. Başarıda status "Published, players get it at their next start." olur. Sonra `busy` false olur ve pencere kapanır.

**`rollback(version)`.** `send("rollback", { version })`; status "Version N is live again." Pencere metni, taslağın en yeni düzenlemeleri koruduğunu açıklar.

**`deleteVersion(version)`.** `send("versions/delete", { version })`; status "Version N is deleted." Backend canlı olanı reddeder (`version_live`); arayüz de canlı sürümde silme düğmesini gizler.

**Her render'da hesaplanan türetilmiş değerler (`if (!draft)` erken dönüşünden sonra).**
- `fallback` = varsayılan dil; `others` = diğer diller.
- `missingIn(language)` = o dil için değeri boş/yok olan metinlerin sayısı.
- `done(language)` = çevrilen yüzde; metin yoksa 100.
- `target` = çevrilmekte olan dil: hâlâ `others` içindeyse `chosen`, değilse en çok eksiği olan (eksiğe göre azalan `toSorted`), o da yoksa `""`.
- `columns` = `everyLanguage` ise tüm diller, değilse `[fallback, target]`.
- `search` = küçük harfe çevrilmiş, trim edilmiş filtre. `texts` = "Only missing" filtresinden (gösterilen herhangi bir sütun boş) ve aramadan (anahtar ya da herhangi bir değer içeriyor) geçen satırlar. `config` = anahtarı eşleşen öğeler.
- `live` = canlı sürüm nesnesi; `versions` = hepsi ya da ilk beşi.

**Ne render eder.** Üç kart ve isteğe bağlı bir pencere.
1. *Publish kartı*: "Version N is live" ya da "Nothing is live yet" başlığı; Publish düğmesi, busy iken ya da değişiklik yokken ve bir şey canlıyken devre dışıdır. Bir ipucu, taslakta yayınlanmamış değişiklik olup olmadığını söyler. Sürüm listesi numarayı, metin ve ayar sayılarını, ne kadar önce olduğunu ve ya bir "Live" etiketini ya da "Make live" ile bir çöp kutusu düğmesini gösterir. Beşten fazla sürüm varsa bir "Show all N versions" anahtarı görünür. `role="status"` olan bir span, `status` değerini gösterir.
2. *Languages kartı*: sayıyla birlikte başlık; bir metin girdisi, henüz eklenmemiş yaygın dillerin datalist'i (İngilizce adlarıyla) ve bir Add düğmesi (boşken devre dışı) içeren bir form. Bir ipucu yedek mantığını açıklar: oyuncu önce kendi dilini, sonra lehçesi olduğu dili, sonra varsayılanı alır. Bir çip grubu: varsayılan dil (tıklanamaz) ve her diğer dil için yüzdesini gösteren bir düğme (100'de `complete` sınıfı). Birine tıklamak `chosen` ayarlar ve `everyLanguage` değerini kapatır. Altında, bir hedef varsa ve "Every language at once" kapalıysa, kaç metnin eksik olduğunu gösteren bir çubuk görünür; üzerinde "Make default" (`defaultLanguage` kaydeder) ve "Remove" (listeyi o dil olmadan kaydeder) vardır.
3. *Entries kartı*: gizli bir dosya girdisi (.csv kabul eder; işleyici aynı dosya tekrar seçilebilsin diye girdi değerini temizler, sonra `importCsv` çağırır); sayıların olduğu Texts/Config anahtarı, bir arama kutusu (yalnızca o sekmede öğe varsa), Import/Export CSV düğmeleri (öğesi olan metinler sekmesinde) içeren bir araç çubuğu; "Only missing" ve "Every language at once" filtre onay kutuları (ikincisi yalnızca varsayılan olmayan birden fazla dil varsa). Metinler sekmesi bir tablo render eder: Key sütunu, `columns` içindeki her dil için `TextCell`'li bir sütun ve bir silme X'i. Boş bir metni kaydetmek o dil için `null` gönderir (siler). Silme X'i tüm anahtar için `null` gönderir. Ayar sekmesi bir `ConfigRow` listesi render eder. Boş durumlar: bir metin boş kartı (Import CSV ve Download a sample) ve `configIdeas` düğmeleriyle bir ayar boş kartı. Filtre tüm satırları gizlediğinde metinler sekmesinde bir "Nothing matches" ipucu görünür (ayar sekmesinde böyle bir ipucu yoktur). Arama kutusu her iki sekmeyi de aynı `filter` metniyle süzer. Son olarak "New key" formu ve `problem` metni.
4. *ConfirmDialog*, `asking` ayarlıyken; başlığı, metni ve düğmesi publish, rollback ve delete için farklıdır; `pending` değeri `busy`'dir; kapatmak `asking` değerini temizler.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlam |
|---|---|---|
| `languagePattern` | `^[a-z]{2,3}(-[A-Za-z0-9]{2,8})*$` | Geçerli dil kodu |
| `keyPattern` | `^[A-Za-z0-9][A-Za-z0-9_.-]{0,127}$` | Geçerli anahtar, en fazla 128 karakter |
| `importRows` | 1000 | İçe aktarma isteği başına satır |
| `shownVersions` | 5 | "Show all" öncesinde görünen sürüm sayısı |
| `commonLanguages` | 43 kod | Dil ekleme kutusundaki öneriler |
| `configIdeas` | 4 öğe | Tek tıkla eklenen başlangıç ayarları |
| En fazla metin / ayar (`errors` içinden) | 5000 / 500 | Backend sınırı, `too_many_keys` |
| Dil başına en fazla boyut (`errors` içinden) | 2 MB | Backend sınırı, `content_too_large` |
| API yolları | GET `/api/game/content?id=`, POST `/api/game/content/{save,publish,rollback,versions/delete}` | Backend çağrıları (`next.config.ts` ile backend'e yönlendirilir) |

## Dikkat edilecek noktalar

- Her POST'a sunucunun yanıtı taslağın tamamıdır. `setDraft(answer)` her şeyi değiştirir, bu yüzden taslak verisinin eski kopyalarını başka bir durumda (state) asla tutmayın.
- `TextCell` ve `ConfigRow`, sunucudan sıfırlanmak için React `key`'ine dayanır. `TextCell` key'i, o hücrenin mevcut sunucu değeridir; değiştirmeyin, yoksa düzenlemeler kaybolur ya da eski metin kalır.
- Bir hücreye yazılan boş metin, o dilin metnini silmek (`null`) demektir, "boşa ayarla" demek değildir.
- CSV içe aktarma asla silmez: boş hücreler atlanır. CSV'deki anahtarlar burada yalnızca trim edilir, doğrulanmaz (ilk hücresi boş bir satır `""` anahtarıyla gönderilir; backend'in bunu reddetmesi gerekir); doğrulamayı backend yapar. Ortadaki bir grubun başarısız olması kısmi bir içe aktarma bırakır.
- CSV ayrıştırıcı yalnızca virgülü destekler. Noktalı virgüllü bir CSV (bazı elektronik tablo yerel ayarları) başlık kontrolünde başarısız olur.
- `importCsv`, başladığında yakalanan `draft`'ı kullanır. Yeni diller yalnızca ilk grupla gönderilir.
- Publish düğmesi, hiçbir şey değişmemişken ve bir şey canlıyken devre dışıdır; hiçbir şey canlı değilken ise etkin kalır, ama backend `nothing_to_publish` yanıtı verebilir.
- Bir sürümü silmek geri alınamaz ve numarası yeniden kullanılmaz (pencere metni). Canlı sürüm silinemez.
- Rollback taslağı korur; taslak o sürüme sıfırlanmaz.
- Hata metinleri bilerek yalnızca İngilizcedir (projenin alışkanlığı gereği); bilinmeyen kodlar genel bir mesaj alır.
- `liveVersion`, `Draft` içinde tanımlıdır ama arayüz onu hiç okumaz.
- Buradaki her şey girdiyi yalnızca kolaylık için kontrol eder. Gerçek doğrulama ve sınırlar backend'dedir; arayüzdeki kalıplara güvenlik olarak güvenmeyin.

## Nasıl değiştirilir

1. **Yeni bir ayar türü ekleme** (örneğin `"color"`): `content-editor.tsx` içinde `ConfigType`'a ve `typeOptions`'a ekleyin, `readValue` içine ve (özel bir gösterim gerekiyorsa) `shownValue` içine bir dal ekleyin. Backend de türü kabul etmelidir (bu modülde değil).
2. **Yeni bir önerilen dil ekleme**: kodunu `commonLanguages` sonuna ekleyin. `languageName` ile bulunan İngilizce adıyla datalist'te görünür.
3. **Yeni bir hata mesajı ekleme**: backend hata kodunu ve İngilizce metni `errors` haritasına ekleyin; `send` bunu otomatik olarak alır.
4. **Taslağı değiştiren yeni bir işlem ekleme** (örneğin "duplicate key"): `save`'e uyuyorsa `Patch`'e bir alan ekleyin, ya da `rollback` gibi `send("<new route>", {...})` çağıran yeni bir işlev yazın, `busy` ve `status` değerlerini aynı şekilde ayarlayın ve bir düğme bağlayın. Onay gerekiyorsa `asking` birleşim (union) türünü ve en alttaki `ConfirmDialog` özelliklerini (props) genişletin.
5. **Görünen sürüm sayısını ya da içe aktarma grup boyutunu değiştirme**: `shownVersions` veya `importRows` değerini düzenleyin (grubu backend istek boyutu sınırının altında tutun).
6. **Sayfa başlığına bilgi ekleme**: `page.tsx` içindeki `Content` bileşenini düzenleyin; sunucuda çalıştığı için render öncesinde sunucu verisini bekleyebilir (await).
