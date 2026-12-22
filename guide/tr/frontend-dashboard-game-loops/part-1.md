# frontend-dashboard-game-loops — bölüm 1: oyun panelindeki Loops sayfaları

## Bu bölüm ne anlatıyor

Ansekai bir oyun backend'idir. Ansekai'de bir **oyun** (game), bir geliştiricinin tek bir projesidir. **Loop**, sunucunun sabit bir hızda, yani **tick rate** (saniyedeki tick sayısı) ile tekrar tekrar çalıştırdığı bir Luau kod parçasıdır (Luau küçük bir betik dilidir). Bir loop'un `tick` fonksiyonu vardır. Dünyalar, boss'lar ve kendi kendine hareket eden her şey için kullanılır. Loop'lar backend üzerinde çalışır (C++ programı; merkezi sunucu olduğunda **main** denir). Bu bölüm yalnızca **tarayıcı tarafını** kapsar: geliştiricinin loop'ları listelediği, oluşturduğu, düzenlediği, yayınladığı, başlattığı, durdurduğu, test ettiği ve sildiği panel sayfaları.

Klasör `Ansekai/frontend/src/app/dashboard/games/[gameId]/loops` yoludur. App Router kullanan bir Next.js (React) uygulamasıdır: `[gameId]` gibi köşeli parantezli klasör adı bir URL değişkenidir. Yani iki ekran şunlardır:

- `/dashboard/games/<gameId>/loops` : loop listesi ve bir log konsolu.
- `/dashboard/games/<gameId>/loops/<loopId>` : tek bir loop'un düzenleyicisi.

Bu dosyaların hiçbirinde backend mantığı yoktur. `/api/game/...` altındaki HTTP route'larını çağırırlar. `next.config.ts` içindeki bir rewrite her `/api/:path*` isteğini backend'e yönlendirir, bu yüzden loop'lar için Next.js API route dosyası yoktur. Gerçek işleyiciler `Ansekai/backend/src/loops/loops.cpp` içindedir (`loops`, `logs`, `plan` ve `dollarsPerMegabyteMinute` alanlarıyla JSON'u o üretir).

## Baştan sona nasıl çalışır

```
/loops (page.tsx, server)
   getGame(gameId) -> redirect to /dashboard if missing
   <LoopList>  (client)
      GET /api/game/loops?id=<gameId>   every 2 s
      POST /api/game/loops/start|stop   per card
      POST /api/game/loops/create       from the "New loop" dialog -> go to editor

/loops/<loopId> (page.tsx, server)
   <LoopEditor key=loopId> (client)
      GET  /api/game/loop?id=&loopId=   first load, then every 2 s (numbers only)
      POST /api/game/loops/save | publish | rate | start | stop | rollback | delete
      POST /api/game/loops/test         (runs the editor text once, nothing saved)
      <ScriptArea kind="loop">          the code / Kumi editor
```

Bir loop'un yaşam döngüsü: geliştirici onu oluşturur (başlangıç koduyla bir taslak), düzenler, taslakları kaydeder, **yayınlar** (publish; bu, numaralı bir sürüm, yani "canlı sürüm" oluşturur), sonra **başlatır**. Çalışan bir loop, yeniden yayınlanarak yeni koda taşınabilir. Eski sürümler "Go back" (geri alma, rollback) ile yeniden canlı yapılabilir. **Kumi**, Ansekai'nin görsel betik yazma (visual scripting) aracıdır; Luau'ya derlenen bir graf çizer. Düzenleyici hem metni hem de çizilen grafı saklar.

Yoklama (polling): iki ekran da sunucuya her 2 saniyede bir (`refreshMs`) sorar; böylece çalışan bir loop'un sayıları (tick'ler, bellek...) sayfa yenilenmeden hareket eder.

## Dosyalar

### `[loopId]/page.tsx` — düzenleyici route'unun server sayfası

Küçük bir server component'tir. Tarayıcı başlığını "Loop · Ansekai" yapar ve düzenleyiciyi `Suspense` içinde gösterir (`Suspense`, beklerken bir yedek içerik gösteren React sarmalayıcısıdır; burada yedek içerik boştur).

#### `metadata`
Next.js sayfa başlığını ayarlamak için bu export'u okur: `Loop · Ansekai`.

#### `Editor({ params })` (özel async fonksiyon)
Yeni Next.js'te `params` bir Promise'tir; `gameId` ve `loopId` değerlerini almak için await edilir. `<LoopEditor key={loopId} .../>` döndürür. `key`, loop id değişirse React'in düzenleyiciyi atıp yeniden kurmasını sağlar; böylece eski metin başka bir loop'a sızmaz. Yalnızca `LoopPage` çağırır.

#### `LoopPage` (varsayılan export)
Sayfanın kendisi. Üretilmiş `PageProps<"/dashboard/games/[gameId]/loops/[loopId]">` tipiyle yazılmıştır. Yalnızca `params` değerini `Suspense` altında `Editor`'a geçirir. Not: bu sayfa `getGame` çağırmaz; loop ya da oyuna erişim izni yoksa düzenleyicinin kendi yüklemesi başarısız olur ve kullanıcıyı listeye geri gönderir (aşağıda `load` bölümüne bakın).

### `[loopId]/loop-editor.tsx` — tek bir loop'un düzenleyicisi (client component)

`"use client"` bunun tarayıcıda çalıştığı anlamına gelir. Solda kod düzenleyicisini, sağda bir yan sütunu ("Run", "Try it", "Versions", silme) gösterir. `../../game.module.css` içindeki CSS sınıflarını kullanır.

#### type `Loop`
Bir `LoopSummary` artı `source` (Luau metni), `graph` (kayıtlı Kumi grafı; `readGraph` kontrol edene kadar tipi bilinmez) ve `versions` (`{version, createdAt}` listesi).

#### type `TestResult`
Test route'unun cevabı: `outcome`, `message`, `logs` (string dizisi), `micros` (harcanan süre) ve `memory` (bayt).

#### sabit `refreshMs` = 2000
Milisaniye cinsinden yoklama aralığı.

#### sabit `rates` = [1, 5, 10, 20, 30, 60]
Tick rate düğmeleri. Bir oran `plan.maxTickRate` değerinden (plan sınırı; plan henüz yüklenmediyse 60 varsayılır) büyükse düğme devre dışı olur.

#### sabit `outcomes`
Test sonucu kelimelerini insanın okuyacağı metne çevirir: `done` Finished, `failed` "Stopped with ansekai.fail" (betik `ansekai.fail` fonksiyonunu bilerek çağırdı), `crashed` Crashed, `timeout` Ran out of time, `memory` Ran out of memory.

#### sabit `problems`
Backend hata kodlarını mesajlara çevirir: `not_published` ("Publish this loop first."), `too_many_running` (plan aynı anda daha fazla loop çalıştırmaya izin vermez), `tick_rate_over_plan`. Başka her kod "Couldn't do that. Try again." olur.

#### `LoopEditor({ gameId, loopId })` (export edilen component)
Düzenleyicinin tamamı. `[loopId]/page.tsx` içindeki `Editor` tarafından çağrılır.

Tuttuğu state'ler: `loop`, `plan`, `price` (megabayt-dakika başına dolar), `start` (başlangıç metni; ilk yüklemeye kadar `null`), `notice` (yeşil mesaj), `problem` (kırmızı mesaj), `pending` (bir istek çalışıyor, düğmeleri devre dışı bırakır), `changed` (kaydedilmemiş düzenlemeler), `asking` (silme onayı açık), `result` (son test), `startGraph`, `drawing` (mevcut betik bir Kumi grafı olduğunda true olur; düzenleyici kartı açık renkli `lightConsole` stilini alır). İki ref vardır: `text` mevcut düzenleyici metnini, `drawn` mevcut grafı tutar. State değil ref oldukları için yazı yazmak tüm sayfayı yeniden render etmez.

İç fonksiyonlar:

- **`post(path, body)`** : `/api/game/loops/<path>` adresine JSON POST eder ve body'ye her zaman `gameId` ile `loopId` ekler. `{ response, answer }` döndürür. `answer`, ayrıştırılmış JSON'dur; gövde JSON değilse `null` olur (bozuk JSON'da asla hata fırlatmaz; ağ hataları fırlatır).
- **`load(signal?)`** : GET `/api/game/loop?id=&loopId=`. Cevap OK değilse (silinmiş, erişim yok) `router.replace` ile listeye gider ve `null` döndürür. Aksi halde `loop`, `plan` ve `price` değerlerini saklar ve loop'u döndürür. İlk yüklemede, 2 saniyelik yoklamada ve her eylemden sonra kullanılır.
- **`useEffect`** : 0 ms'lik bir zaman aşımından sonra ilk `load` çağrısını yapar; başarılı olursa `text`, `drawn` (`readGraph` ile; kayıtlı graf geçerli değilse `null` döner), `drawing`, `startGraph` ve `start` değerlerini doldurur. Sonra `load` fonksiyonunu tekrar çağıran `refreshMs` aralıklı bir interval kurar. Koddaki yorum şunu söyler: düzenleyici metnini korur, yalnızca çalışan loop'un sayıları hareket eder (yoklama `text`, `start` veya `startGraph` değerlerine dokunmaz). Temizlik (cleanup) her iki zamanlayıcıyı da temizler ve fetch'i iptal eder (abort). Yoklamadaki hatalar yok sayılır.
- **`save()`** : mevcut `source` ve `graph` ile `save` POST eder. Cevap OK ise `changed` değerini temizler. `response.ok` döndürür.
- **`act(work)`** : her düğme için sarmalayıcı. `pending` değerini ayarlar, mesajları temizler, `work` işini çalıştırır; hata fırlatılırsa "Can't reach the server. Check your connection." gösterir; sonra `pending` değerini temizler.
- **`saveNow()`** : `save` etrafında `act`; başarıda "Saved." gösterir. Düzenleyicinin `onSave` fonksiyonu olarak da kullanılır (klavyeyle kaydetme).
- **`send(path, body, done)`** : genel eylem. POST eder; OK ise `done` metnini gösterir; başarısızlıkta `code_error` mesajını (backend'in derleme/kontrol hatası metni, örneğin bir Luau sözdizimi hatası) ya da eşlenmiş `problems` metnini gösterir; sonra `load()` ile yeniden yükler. `rate`, `stop`, `start` ve `rollback` için kullanılır.
- **`publish()`** : önce `save()` çağrılır (sonucu kontrol edilmese bile taslak kaydedilir), sonra `publish` POST edilir. Loop çalışıyorsa bildirim farklıdır: "Published, the running loop moved to this code.". Başarısızlıkta `code_error` mesajını ya da genel metni gösterir. Sonra yeniden yükler.
- **`test()`** : `gameId`, `loopId` ve yalnızca düzenleyici metniyle (graf yok) doğrudan `/api/game/loops/test` adresine POST eder. Yan kart, gerçek veri üzerinde bir başlatma (start) ve bir tick çalıştırdığını, sonra her değişikliği geri aldığını söyler; sonuç satırı "test run, nothing was saved" der. Başarıda `result` ayarlanır, aksi halde hata gösterilir.
- **`remove()`** : onay penceresini kapatır, `delete` POST eder ve OK ise listeye gider. Başarısızlıkta hiçbir şey gösterilmez (belirsiz: silme reddedilirse hiçbir mesaj ayarlanmıyor).

Render: `loop` ve `start` oluşana kadar `null` döndürür. Sonra:
- Üst çubuk: geri bağlantısı "Loops", çalışırken yeşil noktalı bir başlık, `<name>.luau` ve bir durum metni (`notice`, ya da `changed` ise "Not saved yet"), "Save draft" ve "Publish" düğmeleri.
- `ScriptArea` (`../../script-area` içinden) `kind="loop"` ile. `onChange` fonksiyonu metni ve grafı ref'lere yazar, `drawing` değerini günceller ve `changed` değerini ayarlar. `error`, `problem` metnini düzenleyicinin içinde gösterir; aynı metin ayrıca bir `codeError` paragrafında da yazdırılır.
- Yan "Run" kartı: `LoopState` rozeti, oran çipleri (`aria-pressed` mevcut oranı işaretler), `loop.stats` varsa bir istatistik listesi (Ticks, Average ms cinsinden, Memory, Skipped = atlanan tick'ler, Errors, "In a month" = `monthlyCost`), son hata metni, Stop ya da Start düğmesi (canlı sürüm yoksa Start devre dışıdır; "Publish to start it." ipucu görünür).
- "Try it" kartı: "Run one tick" ve sonuç (crashed/timeout/memory için mesajı `pre` içinde, ayrıca logları gösterir).
- "Versions" kartı: her sürüm `timeAgo` ile, bir "Live" etiketi ya da bir "Go back" düğmesi ile.
- Silme kartı, `ConfirmDialog` ile ("It stops at once, its code and every version are gone for good.").

### `page.tsx` — liste route'unun server sayfası

#### `metadata`
Başlık "Loops · Ansekai".

#### `Loops({ params })` (özel async fonksiyon)
`gameId` değerini await eder, `@/lib/auth` içinden `getGame(gameId)` çağırır (giriş yapmış kullanıcının oyuna sahip olduğunu veya oyunu görebildiğini kontrol eder). Oyun yoksa: `redirect("/dashboard")`. Aksi halde "Loops" başlığını, bir alt başlığı ve `<LoopList gameId={game.id} />` bileşenini render eder.

#### `LoopsPage` (varsayılan export)
`Loops` fonksiyonunu boş yedek içerikli `Suspense` ile sarar.

### `loop-state.tsx` — paylaşılan tipler ve küçük yardımcılar

`"use client"` yoktur, bu yüzden hem server hem client component'lerde çalışır. Liste ve düzenleyici tarafından import edilir.

#### type `LoopStats`
`ticks`, `skipped`, `errors`, `averageMicros` (bir tick'in mikrosaniye cinsinden ortalama süresi), `memory` (bayt).

#### type `LoopSummary`
`id`, `name`, `tickRate`, `running`, `liveVersion` (sayı, hiç yayınlanmadıysa `null`), `lastError` (string ya da null), `updatedAt`, `stats` (çalışmıyorsa ya da henüz istatistik yoksa null).

#### type `LoopPlan`
`maxLoops`, `maxTickRate`, `budgetMs` (plan sınırları).

#### `LoopState({ loop })`
Küçük bir rozet. `lastError` doluysa: kırmızı "Stopped by an error". Değilse "Running" (`loopOn` stiliyle), "Draft" (canlı sürüm yok) ya da "Stopped". Salt görüntüdür, yan etkisi yoktur.

#### sabit `minutesInMonth` = 30 * 24 * 60
43200 dakika; bir ay 30 gün kabul edilir.

#### `monthlyCost(bytes, dollarsPerMegabyteMinute)`
`$1.23` gibi bir string döndürür: megabayt (bayt / 1e6, ondalık MB) çarpı bir aydaki dakika çarpı fiyat, iki ondalıkla. Bu, "bellek bir ay boyunca böyle kalsaydı" varsayımıyla bir tahmindir. Örnek: 0.00001 fiyatla 2.000.000 bayt, 2 * 43200 * 0.00001 = `$0.86` eder.

#### `megabytes(bytes)`
Bir ondalıkla `"<x.x> MB"` döndürür; 1e6 kullanır (1048576 değil).

### `loop-list.tsx` — loop listesi, loglar ve "New loop" penceresi (client component)

#### type `Log`
`{ loop, failed, message, at }` : tek bir log satırı (bir başlatma, durdurma, hata ya da betikten gelen bir `ansekai.log` satırı).

#### sabit `refreshMs` = 2000
#### sabit `problems`
Hata kodundan metne: `name_taken`, `invalid_name` (adlarda yalnızca harf, rakam ve `_ - . :` kullanılır), `invalid_tick_rate`, `too_many_loops` ("A game can have 50 loops."), `too_many_running`, `not_published`, `tick_rate_over_plan`.

#### `LoopList({ gameId })` (export edilen component)
`page.tsx` içindeki `Loops` tarafından çağrılır. State'ler: `loops` (yüklenirken null), `logs`, `plan`, `price`, `onlyErrors`, `failed` (yükleme hatası), `name`, `rate`, `pending`, `problem` (pencerenin içinde), `message` (start/stop sonrası üstteki hata). `modal`, `<dialog>` öğesine bir ref'tir. `shownLogs` = tüm loglar ya da yalnızca `failed` olanlar.

İç fonksiyonlar:
- **`load(signal?)`** : GET `/api/game/loops?id=<gameId>`; OK olmayan cevapta hata fırlatır; loops, logs, plan ve price değerlerini saklar ve `failed` değerini temizler.
- **`useEffect`** : 0 ms'de bir kez okur, sonra her `refreshMs` sürede okur. `AbortError` yok sayılır; diğer hatalar `failed` değerini ayarlar ve "Couldn't load the loops. Try again." gösterilir. Temizlik zamanlayıcıları temizler ve iptal eder.
- **`switchLoop(loop)`** : loop çalışıyorsa `stop`, değilse `start` POST eder; `gameId` ve `loopId` ile. Başarısızlıkta eşlenmiş mesajı gösterir. Sonra yeniden yükler. (Burada try/catch olmadığı için fetch ağ hatası yakalanmamış bir rejection olur: düğme `void` kullanır.)
- **`create(event)`** : form gönderimi. Varsayılanı engeller, `/api/game/loops/create` adresine kırpılmış (trim) ad, `tickRate` ve `source: loopStarter` (`@/lib/starter-code` içindeki başlangıç kodu) ile POST eder. `id` içeren başarılı cevapta önce pencereyi kapatır (yorum, açık bir modal'ın sonraki sayfayı engellemeye devam edeceğini söyler), adı temizler ve yeni loop'un düzenleyicisine `router.push` yapar. Başarısızlıkta eşlenmiş bir `problem` gösterir.

Render: bir plan ipucu paragrafı (aynı anda kaç loop, en fazla kaç tick, `budgetMs` = tüm loop'ların her saniye paylaştığı kod süresi, üstündeki tick'ler bekler, ve bir loop'un çalışırken, boştayken bile, tuttuğu bellek üzerinden faturalandığı); "No loops yet" yazan boş bir kart ve bir "+ New loop" düğmesi; loop kartlarından oluşan bir ızgara (`toneOf(name)` ile renklendirilen baş harf işareti, ad, `LoopState`, Ticks/Average/Memory ya da son hatayı içeren istatistik listesi, tick rate, "about $X a month" ve yalnızca `liveVersion` null değilse bir Start/Stop düğmesi) ve bir "+ New loop" kartı; All / Errors filtre düğmeli bir "Logs" konsolu (boş durum metinleri: "No errors, nice." ya da "Starts, stops, errors and ansekai.log lines show up here."); bir Name girişi (en fazla 64 karakter) ve saniyedeki tick için bir sayı girişi (en az 1, en çok `plan.maxTickRate` ya da 60) içeren `<dialog>` formu. Log satırları anahtar (key) olarak dizi indeksini kullanır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `refreshMs` (düzenleyici ve liste) | 2000 | ms cinsinden yoklama aralığı |
| `rates` | 1, 5, 10, 20, 30, 60 | Düzenleyicideki tick rate düğmeleri |
| yedek en yüksek tick rate | 60 | Plan henüz yüklenmediğinde kullanılır |
| `minutesInMonth` | 43200 | Ay = 30 gün, maliyet tahmini için |
| loop adı girişi `maxLength` | 64 | Formdaki ad uzunluğu |
| oyun başına loop | 50 | `too_many_loops` metninden (backend uygular) |
| `plan.maxLoops`, `maxTickRate`, `budgetMs` | backend'den | İpucunda gösterilen plan sınırları |
| `dollarsPerMegabyteMinute` | backend'den | MB başına dakika fiyatı, `ansekai::usage::kDollarsPerMegabyteMinute` değerinden |
| API yolları | `/api/game/loops`, `/api/game/loop`, `/api/game/loops/{create,save,publish,rate,start,stop,rollback,delete,test}` | `next.config.ts` ile backend'e yönlendirilir (proxy) |

## Dikkat edilmesi gerekenler

- Hata kodları string olarak eşleştirilir. Backend yeni bir kod eklerse, bunu ilgili dosyadaki `problems` içine ekleyin; iki dosyanın kendi kopyası vardır ve farklıdırlar (liste kopyasında yedi kod, düzenleyici kopyasında yalnızca üç kod var: `not_published`, `too_many_running`, `tick_rate_over_plan`).
- Yoklama her 2 saniyede `loop` değerini değiştirir ama `text`, `drawn` ya da `start` değerlerini asla sıfırlamamalıdır; bunu yalnızca ilk yükleme yapar. Bunu `load` içine taşımayın.
- `publish` önce kaydeder ve kaydetme sonucunu yok sayar. Kaydetme başarısız olsa bile publish devam eder.
- `test` yalnızca metni gönderir, grafı göndermez. Bir Kumi grafı `ScriptArea` tarafından kaynağa derlenir ve `text.current` o derlenmiş kaynaktır.
- `remove`, silme başarısız olursa hata göstermez.
- `LoopEditor`, ilk yükleme başarılı olana kadar hiçbir şey göstermez (`null`); başarısız bir yükleme listeye yönlendirir.
- `megabytes` 1e6 kullanır; başka yerlerdeki bellek sınırları farklı birimler kullanıyor olabilir (belirsiz: bu bölümde kontrol edilmedi).
- `loop-state.tsx` dosyasında `"use client"` yoktur; hook kullanmayın.
- Düzenleyici sayfası oyun erişimini server tarafında kontrol etmez; `/api/game/loop` isteğini reddeden backend'e güvenir.

## Nasıl değiştirilir

1. **Yeni bir tick rate seçeneği eklemek**: sayıyı `[loopId]/loop-editor.tsx` içindeki `rates` dizisine ekleyin. Backend buna izin vermelidir (plan sınırı); düğme `plan.maxTickRate` üstünde devre dışı olur.
2. **Yeni bir backend hata mesajı eklemek**: kodu ve metni `loop-list.tsx` ve/veya `[loopId]/loop-editor.tsx` içindeki `problems` yapısına ekleyin.
3. **Düzenleyiciye yeni bir eylem düğmesi eklemek** (örneğin "Duplicate"): önce bir backend route'u ekleyin, sonra `loop-editor.tsx` içinde "Run" kartındaki bir düğmeden `send("duplicate", {}, "Duplicated.")` çağırın; `send` pending, hatalar ve yeniden yüklemeyi zaten halleder.
4. **Kartlara bir istatistik eklemek**: alanı `loop-state.tsx` içindeki `LoopStats` tipine ekleyin, sonra hem `loop-list.tsx` hem de `loop-editor.tsx` içindeki `loopStats` listesine bir `<div><dt>..</dt><dd>..</dd></div>` ekleyin.
5. **Maliyet tahminini değiştirmek**: `loop-state.tsx` içindeki `monthlyCost` / `minutesInMonth` değerlerini düzenleyin; fiyatın kendisi backend'den gelir.
