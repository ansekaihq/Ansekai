# frontend-dashboard-game-storage — bölüm 1: Panelde bir oyunun Storage sekmesi

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (game backend). Panel (Next.js ve React ile yazılmış web yönetim ekranı), bir oyun geliştiricisinin tek bir oyunu yönetmesini sağlar. Bu modül, o oyunun "Storage" sekmesidir ve `/dashboard/games/[gameId]/storage` yolunda durur. Storage dosya modülüdür: bir oyunun sakladığı her dosya (resimler, seviyeler, ses, oyuncu yüklemeleri) dosya yaşadığı sürece değişmeyen bir id alır ve SDK dosyaya bu id ile ulaşır. Kura, baytları gerçekten tutan, Ansekai içindeki nesne deposudur (object store); bu sayfa onun önündeki ekrandan ibarettir.

Sekme üç dosyadan oluşur. `page.tsx` sunucu sayfasıdır: oyunu yükler, başlığı, ayar düğmesini ve dosya tarayıcısını ekrana koyar. `storage-settings.tsx` modülün ayar çekmecesidir (drawer); dosya kuralları için "Files" adlı fazladan bir sekmesi vardır (kim yükleyebilir, varsayılan erişim, boyut sınırları, baytların izlediği yol). `file-browser.tsx` en büyük dosyadır: klasörleri, sürükle-bırak yüklemeyi, ilerleme çubuklarını ve yeniden adlandırma, taşıma, değiştirme, silme, bağlantı kopyalama ve indirme için bir ayrıntı penceresini içeren küçük bir dosya yöneticisidir.

Önemli fikir: "home", oyunu çalıştıran sunucudur (node). Panel ayarlar ve listeleme için ana sunucuyla konuşur, ancak dosya baytları kısa ömürlü bir "ticket" (bir token) ile doğrudan tarayıcı ile home arasında gider. Ana sunucu bir akışı home'a aktaramaz, bu yüzden bunu tarayıcı kendisi yapar.

## Baştan sona nasıl çalışır

```
Browser opens /dashboard/games/<id>/storage
  page.tsx (server)   -> getGame(gameId)  -> redirect to /dashboard if missing
     |-- StorageSettings (client)  -> ModuleSettings + extra tab "Files" (FileRules)
     |-- FileBrowser (client)
            useHome: POST /api/game/ticket {gameId} -> {url, ticket}; repeats every 4 min
            (nothing is drawn until the ticket answer arrives)
            Files:
              GET  /api/game/storage?id&folder[&after]      -> Page (folders, files, next, count, bytes)
              POST <home>/api/storage/upload?gameId&name&access&folder   (XHR, header X-Ansekai-Ticket, body = the file)
              POST /api/game/storage/update | url | delete | folder | folder/move | folder/delete
            FileDetail / FolderDialog open as <dialog> elements
```

Olayların sırası: sayfa sunucuda çizilir, ardından istemci bileşenleri başlar. `FileBrowser`, `useHome` bir ticket alana kadar hiçbir şey göstermez. Sonra `Files` kök klasörün ilk sayfasını getirir. Yüklemeler home'a gider. Geri kalan her şey (yeniden adlandırma, taşıma, silme, bağlantılar, klasörler) panelin kendi `/api/game/storage/...` yollarından geçer. Bir değişiklikten sonra liste ya yerelde yamalanır (yükleme, silme, değiştirme) ya da bir `version` sayacı artırılarak yeniden çekilir (taşıma, klasör değişiklikleri).

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/page.tsx` — sekmenin sunucu sayfası

Bir sunucu bileşenidir (server component). Tarayıcı başlığını ayarlar, başlığı, ayarları ve tarayıcıyı çizer. Dosyalara kendisi dokunmaz.

#### `metadata`
Next.js metadata nesnesi. Başlık "Storage · Ansekai".

#### `Storage({ params })` (async, özel)
`params`'ı bekler (bu Next sürümünde params bir Promise'tir), `gameId`'yi okur ve `@/lib/auth` içinden `getGame(gameId)` çağırır. Oyun yoksa (bulunamadı ya da sizin değil) `redirect("/dashboard")` çağırır. Aksi halde şunları çizer: `<h1>Storage</h1>` ile `StorageSettings` içeren bir başlık satırı (`game.id`, `config` olarak `game.modules.storage` ve `webSdk` = `game.sdks` içinde "web" olup olmadığı verilir), ardından her dosyanın id'sini ömür boyu koruduğunu söyleyen bir alt başlık, sonra `game.id` ve `defaultAccess` = `game.modules.storage.settings.defaultAccess` (ayarlı değilse "private") ile `FileBrowser`. Yalnızca `StoragePage` tarafından çağrılır. Yan etki: `getGame` üzerinden bir arka uç okuması.

#### `StoragePage({ params })` (varsayılan export)
Yol (route) bileşeni. `Storage` veri beklediği için onu `<Suspense fallback={null}>` içine sarar. `PageProps<"/dashboard/games/[gameId]/storage">` prop tipi, Next'in ürettiği yardımcı bir tiptir. Next yönlendiricisi tarafından çağrılır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/storage-settings.tsx` — "Files" sekmeli ayar çekmecesi

Bir istemci bileşeni dosyasıdır (`"use client"`). Ortak `ModuleSettings` bileşenini (her modülün sahip olduğu ayar çekmecesi: bağlantı modu, sekmeler vb.) yeniden kullanır ve ona yalnızca Storage'a özgü tek bir `extra` sekme verir.

#### `StorageSettingsProps` (tip)
`gameId`, `webSdk` (boolean, oyunun web SDK kullanıp kullanmadığı), `config` (modül yapılandırması artı `StorageSettings` tipinde `settings`).

#### `megabyte` (sabit)
`1000 * 1000`. Not: ondalık megabayt, 1024 tabanlı değil. Form MB gösterir, API bayt alır.

#### `roadNames` (sabit)
Gerçek bir yolu ("http", "websocket", "webtransport") ipucu cümlesinde kullanılan ifadeye eşler. "auto" bunun dışındadır.

#### `fileRoads` (sabit)
"Road of the bytes" için dört radyo seçeneği: auto, http, websocket, webtransport; her birinin bir etiketi ve tek satırlık bir metni vardır. WebTransport metni, UDP'nin engellendiği yerlerde WebSocket'e düştüğünü söyler.

#### `FileRules({ gameId, mode, settings, onSaved })` (özel bileşen)
"Files" sekmesinin formu. State: `uploads` (oyuncu yüklemeleri açık/kapalı, varsayılan true), `access` (yeni dosyanın varsayılan erişimi, varsayılan "private"), `size` (metin, en büyük dosya MB olarak, varsayılan 10 MB), `count` (oyuncu başına dosya, varsayılan 100), `road` (varsayılan "auto"), `pending` ve `status` ("saved", "invalid", "failed" ya da null). `chosen` hesaplanır: road "auto" ise storage bağlantı `mode` değerini izler (websocket ya da webtransport kalır, geri kalan her şey "http" olur); aksi halde yolun kendisidir. Yalnızca ipucu metni için kullanılır.

Radyo grupları `role="radio"` taşıyan sade düğmelerdir; "Access" listesi `@/lib/modules` içindeki `storageAccess` değerinden gelir.

#### `FileRules.save()` (iç fonksiyon)
`pending`'i ayarlar, `/api/game/storage/settings` adresine şu alanlarla JSON POST eder: `gameId, playerUploads, defaultAccess, maxFileSize` (MB çarpı 1.000.000, yuvarlanmış), `maxFilesPerPlayer` (yuvarlanmış) ve `fileRoad`. OK gelirse: status "saved" olur ve `onSaved()` çağrılır (bu, `ModuleSettings`'e bir şeyin değiştiğini bildirir). HTTP 400 gelirse: "invalid" (mesaj: bir dosya 0,001 ile 5000 MB arasındadır ve bir oyuncunun 1 ile 10000 arasında dosyası olur). Diğer durumlar ya da bir ağ hatası: "failed". Sınır durumları: girdilerde `min`/`max` vardır ama kullanıcının hatalı sayı göndermesini hiçbir şey engellemez, bu yüzden gerçek denetim sunucunun 400 yanıtıdır. İpucu, son sözün plana (ücretli kademe) ait olduğunu söyler; yani plandan büyük bir boyut girilse bile plan tarafından kesilir.

#### `StorageSettings({ gameId, config, webSdk })` (export edilir)
`module="storage"` ve `extra={{ label: "Files", panel: (onSaved) => <FileRules .../> }}` ile `ModuleSettings` çizer. `page.tsx` tarafından çağrılır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/file-browser.tsx` — dosya yöneticisi

İstemci bileşeni dosyası. Tipleri, küçük yardımcıları, ticket hook'unu, iki pencereyi (dialog) ve ana tarayıcıyı barındırır.

#### `StoredFile` (export edilen tip)
Sunucunun tarif ettiği tek bir dosya: `id`, `name`, `contentType`, `size` (bayt), `etag` (sürüm etiketi, önbellekleri (cache) aşmak için kullanılır), `access` (private, players ya da public), `folder` (başında eğik çizgi olmayan yol, "" kök demektir), `ownerId` (oyuncu id'si ya da oyunu belirten null), `createdAt`, `updatedAt`. Yalnızca bu dosya kullanır (grep başka bir içe aktaran bulmadı).

#### `StoredFolder`, `Page`, `Upload` (tipler)
`StoredFolder`: `name`, `path`, `files` (içindeki sayı), `bytes`. `Page`: tek bir listeleme yanıtı; `folder`, `files`, `folders`, `next` (sonraki sayfa için imleç ya da null), `count` ve `bytes` (tüm oyun için toplamlar, başlıkta gösterilir). `Upload`: tek bir yüklemenin arayüz durumu: `key`, `name`, `loaded`, `total`, `problem`.

#### `accessStyle` (sabit)
Her erişim değerini bir CSS sınıfına eşler (`accessTag`, artı `accessPlayers` ya da `accessPublic`).

#### `problems` (sabit)
Sunucu hata kodlarını anlaşılır metne eşler: `file_too_large`, `storage_full`, `too_many_files`, `too_many_folders`, `game_locked`, `invalid_file_name`, `invalid_content_type`, `invalid_folder` (1 ile 100 karakter arası en fazla 16 klasör, `.` ya da `..` yok) ve `network` (yükleme yarıda kesildi, `send`'in kendisi ayarlar).

#### `linkSeconds`, `fileDrag`, `doneShownMs`, `ticketRefresh` (sabitler)
`linkSeconds` = 24 saat, imzalı bir bağlantının ömrü. `fileDrag` = `"application/x-ansekai-file"`, sürüklenen bir dosya satırının bilgisayardan sürüklenen dosyalardan (onlar `Files` taşır) ayırt edilmesi için özel bir sürükleme tipi. `doneShownMs` = 2500, biten bir yüklemenin listede ne kadar kalacağı. `ticketRefresh` = 4 dakika, çünkü bir ticket 5 dakika yaşar.

#### `kindOf(file)`
Dosya simgesi için 4 harfli büyük harfli bir etiket döndürür: adın uzantısı, nokta yoksa content type içindeki eğik çizgiden sonraki kısım. Örnek: `level.json` "JSON" verir; `text/plain` tipindeki `readme` adlı dosya "PLAI" verir (4'e kesilir). Dosya satırı ve `FileDetail` tarafından çağrılır.

#### `parentOf(path)`
Üst klasörün yolu: son `/` işaretinden öncesi, kök için "". `a/b/c`, `a/b` verir.

#### `cleanFolder(path)`
`/` üzerinden böler, her parçayı kırpar (trim), boş parçaları atar, yeniden birleştirir. Yani `" a // b "`, `a/b` olur. `FileDetail` (taşıma) ve `FolderDialog` tarafından kullanılır.

#### `closeOnBackdrop(event)`
`<dialog>` için: dialog elemanı kutusunun arkasındaki ekranı doldurur, bu yüzden arka plana tıklamanın hedefi dialog'un kendisidir. Tıklamanın kutu dikdörtgeninin dışında olduğunu denetler ve sonra `close()` çağırır.

#### `send(url, ticket, file, onProgress)`
Bir dosyayı `XMLHttpRequest` ile yükler (fetch yükleme ilerlemesini bildiremez). POST; `Content-Type` dosya tipi ya da `application/octet-stream`. Bir ticket varsa `X-Ansekai-Ticket` başlığına konur (yükleme dosyaları değiştirdiği için bilerek adresin dışında tutulur). `upload.onprogress`, `onProgress(loaded)` çağırır. `{ status, body }` değerine her zaman çözülen (asla reddedilmeyen) bir promise döndürür: yüklenince JSON ayrıştırmayı dener (ayrıştırma hataları yok sayılır, body `{}` kalır); ağ hatasında `{ status: 0, body: { error: "network" } }` ile çözülür. `FileDetail.replace` ve `Files.upload` tarafından çağrılır.

#### `Search({ value, onChange })`
Büyüteç simgeli bir arama girdisi, yer tutucu metni "Filter by name or id". Salt arayüz. `Files` tarafından kullanılır.

#### `Home` (tip) ve `HomeContext`
`Home` = `origin` (home sunucusunun URL'si; boşsa ana sunucunun kendisi demektir), `ticket` ve başlık gönderemeyen şeyler (resim, ses, video etiketleri, indirmeler) için adres kuran `link(path, params)`; bu yüzden orada ticket sorgu dizesine (query string) girer. `HomeContext`, varsayılanı boş origin ve ticket olan bir React context'idir.

#### `useHome(gameId)` (hook)
POST `/api/game/ticket` ve `{ gameId }` ile `{ url, ticket }` getirir; hemen, sonra her `ticketRefresh` sürede bir. Hataları yok sayar (eski ticket kalır) ve bileşen kaldırıldıktan (unmount) sonra gelen yanıtları yok sayar (`active` bayrağı). İlk yanıta kadar `null`, sonrasında bir `Home` döndürür. `link` fonksiyonu `ticket`'i yalnızca boş değilse sorguya ekler. Not: her render'da yeni bir `Home` nesnesi döndürülür, bu yüzden `FileBrowser`'ın her render'ında context değeri değişir (küçük bir maliyet, hata değil). `FileBrowser` tarafından çağrılır.

#### `FileDetail({ gameId, file, onClose, onChanged, onDeleted })`
Tek bir dosya için pencere. Mount olduğunda `showModal()` ile kendini açar. Önizleme: content type bununla başlıyorsa image, audio ya da video etiketleri; `home.link("/api/storage/file", { id })` artı `&v=<etag>` kullanılır, böylece değiştirilmiş bir dosya önbellekten sunulmaz; aksi halde `kindOf` içeren renkli bir kutu. (Kod, Next'in görsel optimize edicisinin panel çerezi (cookie) olmadığı için kullanılmadığını not eder.) Alanlar: yeniden adlandırma (en fazla 255), klasör taşıma (en fazla 512), bilgiler (ID tıklayınca kopyalanır, boyut, tip, sahip, değişiklik zamanı), erişim radyosu, değiştirme ilerleme çubuğu, durum satırı, Delete, Replace, Copy link, Download düğmeleri (Download, `download` özniteliği olan bir anchor'dır).

İç fonksiyonlar:
- `post(path, body)`: `gameId` ve `fileId` birleştirilerek `/api/game/storage/<path>` adresine POST eder. `pending`'i ayarlar. Hatada `problem`'i `problems` içinden ya da bir varsayılandan ayarlar ve null döndürür; aksi halde ayrıştırılmış yanıtı (`file`, `url`, `error`) döndürür.
- `copy(text, label)`: panoya (clipboard) yazar, notu ayarlar; pano engelliyse not "Copying isn't allowed here." olur.
- `change(changes)`: name, access ya da folder ile `post("update", ...)` çağırır; başarıda `onChanged(answer.file)` çağırır ve "Saved." notunu koyar.
- `link()`: `post("url", { expiresIn: 86400 })` çağırır; dönen yol ile `origin + url` kopyalar (origin home'dur, boşsa sayfanın kendi origin'i) ve "A link for 24 hours is copied." notunu koyar.
- `replace(chosen)`: yeni baytları `<home>/api/storage/upload?gameId&id=<file id>&name=` adresine yükler (boş name, böylece eski ad kalır; `id` sorgusu sunucunun yerinde değiştirmesini sağlar). Dosyalı 200 durumunda: `onChanged` ve "New bytes, the same id." notu; aksi halde bir sorun mesajı.
- `remove()`: `post("delete")`, sonra `onDeleted()` ve pencereyi kapatır. Delete düğmesi önce `asking`'i ayarlar, bu da bir `ConfirmDialog` gösterir, çünkü silinmiş bir id asla geri gelmez.

Yeniden adlandırma düğmesi `pending`, değişmemiş ya da boş olduğunda devre dışıdır; Move, temizlenmiş klasör mevcut klasöre eşitken devre dışıdır. `Files` tarafından `key={chosen.id}` ile çağrılır, böylece state her dosya için sıfırlanır.

#### `FolderDialog({ gameId, folder, parent, onClose, onDone })`
Bir klasör oluşturmak (`folder` null) ya da mevcut bir klasörü yeniden adlandırmak/taşımak/silmek için pencere. Son yol `target`, `cleanFolder(parent/name)` değeridir. İç fonksiyonlar: `post(path, body)` (`/api/game/storage/<path>` adresine POST; başarıda `onDone()` çağırır ve kapatır; `problems` içinde metni olan bir hatada onu, başka bir 400'de geçersiz klasör mesajını, diğer her durumda genel bir mesajı gösterir) ve `save()` (yeni: `post("folder", { path: target })`; farklı bir hedefi olan mevcut: `post("folder/move", { from, to })`; aynı yol: yalnızca kapatır). Girdide Enter kaydeder. Delete (yalnızca mevcut klasörlerde) `ConfirmDialog` ile sorar ve sonra `post("folder/delete", { path })` çağırır; metin içindeki tüm dosyaların da gideceği konusunda uyarır. Make/Save düğmesi, target boşken devre dışıdır. Klasördeki dosyalar taşınınca id'lerini korur.

#### `FileBrowser({ gameId, defaultAccess })` (export edilir)
Giriş noktası. `useHome` çağırır; bilinene kadar null döndürür ("oyunun sunucusu bilinene kadar bir yükleme yanlış olana gidebilir"). Sonra `Files`'ı `HomeContext` içine sarar. `page.tsx` tarafından çağrılır.

#### `Files({ gameId, defaultAccess })` (özel, ana bileşen)
State: `folder` (geçerli yol), `page`, `version` (yeniden yükleme sayacı), `loadingMore`, `failed`, `filter`, `access` (yeni yüklemelerin erişimi, `defaultAccess` ile başlar), `uploads`, `dragging`, `target` (sürüklenen dosya satırının altındaki klasör), `chosen` (ayrıntı penceresindeki dosya), `editing` (bir klasör, "new" ya da null), ref'ler `picker` ve `nextKey`.

Türetilmiş değerler: `current`, yalnızca `page.folder === folder` ise `page`'dir (böylece başka bir klasörün yavaş gelen yanıtı yeni klasörün altında asla görünmez). `wanted`, küçük harfe çevrilmiş ve kırpılmış filtredir. `shownFolders` ada göre eşleşir; `shown` dosyalar ada ya da id öneki (prefix) ile eşleşir. `crumbs`, ekmek kırıntısı (breadcrumb) listesidir.

Effect'ler ve fonksiyonlar:
- Yükleme effect'i: `gameId`, `folder` ya da `version` değişince `/api/game/storage?id&folder` adresini bir `AbortController` ile getirir, `page`'i ayarlar ve `failed`'i temizler; OK olmayan yanıt hata fırlatır; abort hataları yok sayılır; temizlikte (cleanup) iptal eder.
- `open(path)`: klasörü değiştirir ve filtreyi temizler.
- `loadMore()`: `current.next` varsa `after=<cursor>` ile getirir ve yeni dosyaları ekler, zaten bilinen id'leri atlar ve eski klasör listesini korur. Hatalar `failed`'i ayarlar.
- `changeUpload(key, change)`: tek bir yükleme kaydını yamalar.
- `upload(files)`: başlangıçtaki klasörü hatırlar (`into`), kayıtları ekler, sonra birbiri ardına yükler (bir geliştirici bir klasör dolusu varlık (asset) bıraktığında sunucu bunları sıra halinde alır). URL: `<home>/api/storage/upload?gameId&name&access&folder`. Dosyalı 201 durumunda, yeni dosya gösterilen klasöre aitse listenin en üstüne koyar, `count` ve `bytes` değerlerini artırır, bitti olarak işaretler ve kaydı 2,5 sn sonra kaldırır. Aksi halde kayıt sorunu gösterir ve kapatılana kadar kalır.
- `moveFile(id, to)`: `folder` ile POST `/api/game/storage/update`; başarı `version`'ı artırır (yeniden yükleme), başarısızlık `failed`'i ayarlar.
- `dropped(event)`: bilgisayardan dosya bırakılması `upload`'ı başlatır.
- `folderDrop(path)`: bir klasör hedefi için sürükleme işleyicileri (handler) döndürür. Yalnızca sürükleme `fileDrag` taşıyorsa tepki verir; vurgu için `target`'ı ayarlar; bırakıldığında id'yi okur ve `moveFile` çağırır, olayın yayılmasını (propagation) durdurur, böylece dıştaki bölüm bunu yükleme saymaz.
- `replaced(file)`: yeniden adlandırma, taşıma, erişim değişikliği ya da değiştirmeden sonra: listeyi yamalar (kaydı değiştirir; klasörü değiştiyse kaldırır; `bytes`'ı boyut farkı kadar düzeltir), `chosen`'ı yeni dosyaya ayarlar ve klasör değiştiyse `version`'ı artırır. Bu, `FileDetail`'e `onChanged` olarak verilir.
- `deleted(file)`: listeden kaldırır ve `count` ile `bytes`'ı düşürür.

Çizim: sayılar (`toLocaleString("en-US")`) ve toplam boyut içeren başlık, yeni dosyaların erişimi için bir `Select`, "New folder" ve "Upload" düğmeleri ile gizli bir çoklu dosya girdisi, ekmek kırıntısı `nav` (her kırıntı aynı zamanda bir bırakma hedefidir), ilerleme çubuklu yükleme listesi, arama kutusu, boş durum düğmesi, "nothing matches" mesajı, tablo (bir klasörün içindeyken ve filtre yokken bir "Up" satırı, "..." düzenleme düğmeli klasör satırları, sürüklenebilen ve `FileDetail` açan dosya satırları), bir "Show more" düğmesi, bir hata satırı, tüm bölümü kaplayan "Drop to upload" katmanı ve iki pencere. Dosya satırları tür simgesini (rengi `toneOf` verir), adı ve id'yi, boyutu, erişim etiketini, sahibi ("The game" ya da `Player` artı sahip id'sinin ilk 8 karakteri) ve ne kadar önce olduğunu gösterir. İçe aktarılan yardımcılar: `@/lib/format` içinden `bytes`, `timeAgo`, `toneOf`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `megabyte` | 1,000,000 | Ayar formunda MB'tan bayta çevirme |
| default max file size | 10 MB | `maxFileSize` ayarlı değilken form varsayılanı |
| default files per player | 100 | `maxFilesPerPlayer` ayarlı değilken form varsayılanı |
| file size input range | 0.001 to 5000 MB | form min/max, dışında sunucu 400 yanıtlar |
| files per player range | 1 to 10000 | aynı |
| default access | "private" | `defaultAccess` ayarlı değilken |
| default player uploads | true | `playerUploads` ayarlı değilken |
| default road | "auto" | `fileRoad` ayarlı değilken |
| `linkSeconds` | 86400 | imzalı bağlantı ömrü (24 sa) |
| `ticketRefresh` | 240000 ms | ticket yenileme (ticket 5 dk yaşar) |
| `doneShownMs` | 2500 ms | biten yükleme görünür kalır |
| `fileDrag` | `application/x-ansekai-file` | bir dosya satırını taşımak için sürükleme tipi |
| name max length | 255 | yeniden adlandırma girdisi |
| folder max length | 512 | klasör girdileri (sunucu kuralı: 16 seviye, her biri 1 ile 100 karakter) |

## Dikkat edilmesi gerekenler

- Yüklemeler ana sunucuya değil home'a gider. Ticket çağrısı başarısız olursa `FileBrowser` sonsuza dek boş kalır (`useHome` başarılı olana kadar hiçbir şey çizilmez ve hatalar sessizdir).
- Ticket'lar 5 dakika sonra sona erer ve her 4 dakikada bir yenilenir. Süresi dolmuş bir ticket ile başlayan yükleme başarısız olur (sorun ya da `network` olarak gösterilir).
- Resim, ses, video ve indirme bağlantıları ticket'ı adrese koyar; yüklemeler başlığa koyar. Bir yükleme ticket'ını URL'ye taşımayın.
- `current`, başka bir klasörün sayfasını gizler; yüklemeyi değiştirirken bu denetimi koruyun.
- `loadMore` eski `folders`'ı korur ve yalnızca dosya ekler; `upload` yerelde `count`'u artırdıktan sonra, sonraki tam bir yeniden yükleme her şeyi sunucudan sıfırlar.
- `replaced` fonksiyonu, yeniden yükleme kararını verirken closure'daki `chosen` ile karşılaştırır; bu, o dosya için açılmış pencereden çalıştığı için işe yarar.
- Dosyalar "önce listele, sonra yamala" modeli sırasındadır: yüklemeler yeni dosyayı yerelde en üste koyar, bu da yeniden yüklemeden sonra sunucunun kendi sırasından farklı olabilir.
- Silinmiş bir dosya id'si asla geri gelmez ve bir klasörü silmek içindeki tüm dosyaları siler; ikisi de önce sorar.
- Ayar formundaki sayılar yalnızca ipucudur; kararı sunucu (ve plan) verir.
- Mesajlar yalnızca İngilizcedir ve burada koda sabit yazılmıştır.
- `/api/game/storage/*` ve `/api/game/ticket` sunucu yolları bu klasörde değildir ve frontend'de hiç `src/app/api` klasörü yoktur. `next.config.ts` içinde her `/api/:path*` isteğini arka uca (`backendUrl`) gönderen bir rewrite vardır; yani bu yollar Next'te değil arka uçta durur.

## Nasıl değiştirilir

1. Yeni bir dosya eylemi ekleyin (örneğin "duplicate"): `FileDetail`'e bir düğme ekleyin, `post("duplicate", {})` çağıran bir iç fonksiyon yazın ve başarıda `onChanged`/`onDeleted` çağırın ya da `version` ile yeniden yükleyin. İlgili panel yolu ve arka uç önceden var olmalıdır.
2. Yeni bir erişim seviyesi ekleyin: `src/lib/modules.ts` içindeki `storageAccess`'e ekleyin, CSS sınıfını `file-browser.tsx` içindeki `accessStyle`'a ekleyin ve `@/lib/auth` içindeki `StorageAccess` tipini güncelleyin.
3. Yeni bir hata mesajı ekleyin: sunucu kodunu ve metni `file-browser.tsx` içindeki `problems`'a ekleyin.
4. Ayarlara yeni bir dosya kuralı ekleyin: `FileRules` içine state ekleyin, `save()` gövdesinde gönderin ve `@/lib/auth` içindeki `Settings` tipini ve ayar yolunu genişletin.
5. Baytlar için yeni bir yol ekleyin: `@/lib/auth` içindeki `FileRoad`'u, `storage-settings.tsx` içindeki `fileRoads` ve `roadNames`'i ve `chosen` hesaplamasını genişletin.
