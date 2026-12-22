# frontend-dashboard-game-realtime — bölüm 1: Realtime Database sayfası

## Bu bölüm nedir
Ansekai, oyunlar için bir backend'dir. Bir oyunun birkaç modülü vardır (auth, data, realtime, plugins, storage, cache, content). Panel (panel), oyun sahibinin oyunu yönettiği Next.js web arayüzüdür. Bu bölüm `/dashboard/games/[gameId]/realtime` sayfasını anlatır. Bu sayfa **Realtime Database** içindir: oyunun bütün oyuncularının paylaştığı bir değer ağacıdır. Bir değer değiştiğinde, onu dinleyen her istemci (client) değişikliği anında duyar.

Sayfa üç küçük dosyadan oluşur. `page.tsx` bir sunucu bileşenidir (server component): oyunu yükler, başlığı, ayar düğmesini ve tarayıcıyı (browser) yerleştirir. `realtime-browser.tsx` bir istemci bileşenidir (client component): klasörleri açabildiğiniz, değerleri düzenleyip ekleyip silebildiğiniz bir ağaç görünümüdür. `realtime-settings.tsx` de ortak modül ayarlarına "Paths" erişim kuralları sekmesini ekleyen bir istemci bileşenidir.

Sözlük: **path** (yol), `config/version` gibi eğik çizgiyle ayrılmış bir addır. **node** (düğüm), bir path'te saklanan değerdir; bir `version` numarası (iki kişinin aynı anda düzenlemesini fark etmek için kullanılır) ve bir `access` (erişim) seviyesi vardır. **Klasör** (folder), altında değerler bulunan bir path'tir. Bu dosyaların hiçbiri veritabanıyla doğrudan konuşmaz: `/api/game/realtime...` route'larını çağırırlar. Bu route'lar frontend'de değildir: C++ backend tarafından `Ansekai/backend/src/realtime/routes.cpp` içinde kaydedilir (frontend'de `app/api/game/realtime` klasörü yoktur).

## Baştan sona nasıl çalışır
```
browser opens /dashboard/games/<id>/realtime
  page.tsx: RealtimePage -> Suspense -> Realtime (async)
     getGame(gameId)  -> no game? redirect /dashboard
     renders title + <RealtimeSettings/> + <RealtimeBrowser/>
RealtimeBrowser (client)
  mount -> refresh(): GET /api/game/realtime?id&path  for "" and every open path
  every 10 s -> refresh() again
  click folder -> toggle() -> readLevel(path)
  click value  -> startEdit(): simple value = inline input, object/list = ValueEditor dialog
  Enter        -> saveInline(): POST /api/game/realtime/set {gameId,path,value,version}
  x button     -> ConfirmDialog -> remove(): POST .../delete  or  .../delete-tree (loop)
```
Ağaç, `levels` olarak saklanır: bir klasör path'inden o klasörün çocuklarının listesine giden bir eşleme (map). Kök klasörün path'i `""` değeridir. Yalnızca açılan seviyeler yüklenir, bu yüzden çok büyük bir veritabanı hiçbir zaman bütünüyle yüklenmez.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/page.tsx` — oyunu yükleyen ve tarayıcıyı gösteren sunucu sayfası

`@/lib/auth` içinden `getGame`'i, `../game.module.css` içinden ortak stilleri ve iki istemci bileşenini içe aktarır (import).

#### `metadata`
Next.js sayfa metadata'sı. Başlık "Realtime Database · Ansekai" şeklindedir.

#### `Realtime({ params })` (özel async bileşen)
`params`'ı bekler (await; bu Next.js sürümünde params bir promise'tir), `gameId`'yi alır ve `getGame(gameId)` çağırır. Oyun yoksa (bulunamadı ya da size ait değil) `redirect("/dashboard")` çağırır. Aksi halde `<RealtimeSettings gameId config webSdk>` içeren başlık satırını, bir alt başlığı ("Values that everyone in <game name> shares, ...") ve `<RealtimeBrowser gameId>` bileşenini çizer. `config`, `game.modules.realtime` değeridir; `webSdk`, `game.sdks` içinde `"web"` varsa true olur (ayar bileşeni bunu kullanır). Yalnızca `RealtimePage` tarafından çağrılır. Yan etki: `getGame` üzerinden sunucu tarafında veri çekme.

#### `RealtimePage({ params })` (varsayılan dışa aktarım, default export)
Route bileşenidir. `Realtime`'ı `<Suspense fallback={null}>` içine sarar; böylece sayfa akış halinde (stream) gelir ve oyun yüklenirken hiçbir şey göstermez. `PageProps<"/dashboard/games/[gameId]/realtime">`, `params`'ın tipini veren typed-routes yardımcısıdır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/realtime-settings.tsx` — ek "Paths" sekmeli ayar düğmesi

Bir istemci bileşenidir (`"use client"`). Durum (state) tutmaz. Genel `ModuleSettings` bileşenini (`../module-settings` içinde, bu bölümün dışında) `module="realtime"` ile çizer ve ona bir `extra` sekmesi verir.

#### `RealtimeSettingsProps` (tip)
`gameId: string`, `webSdk: boolean`, `config: ModuleConfig & { settings: Settings }`; burada `Settings`, `@/lib/auth` içindeki `RealtimeSettings` tipidir (`defaultAccess?` ve path'ten erişime giden `paths?` eşlemesi).

#### `RealtimeSettings({ gameId, config, webSdk })`
Bir `extra` nesnesiyle `<ModuleSettings>` döndürür: `label: "Paths"` ve `panel: (onSaved) => <AccessRules ... />`. `AccessRules` bileşeni (bu bölümün dışında) bir kural düzenleyicisidir. Şunları alır:
- `endpoint="/api/game/realtime/rules"` ve `field="paths"`: nereye ve hangi alan adıyla kaydedeceği.
- `options={realtimeAccess}`: `@/lib/modules` içindeki dört erişim seviyesi: public (oyun anahtarına sahip herkes okur, giriş yapmadan bile), players (giriş yapmış oyuncular okur), shared (giriş yapmış oyuncular okur ve yazar), server (istemciler göremez).
- `fallback`: `config.settings.defaultAccess ?? "public"`; hiçbir kural eşleşmediğinde kullanılan seviye.
- `rules`: `config.settings.paths ?? {}`.
- `newRule="players"`: yeni eklenen bir kuralın başladığı seviye. `placeholder="events/summer"`.
- `hint`: "A rule covers everything under its path, the closest rule wins. Only the panel writes unless a path is shared." Yani panel her zaman yazabilir, istemciler yalnızca seviyesi `shared` olan yerlere yazabilir.
- `title`, `save` metinleri ve `onSaved`; `ModuleSettings`'in kaydetten sonra yenilenebilmek için verdiği geri çağrıdır (callback).
Yalnızca `page.tsx` tarafından çağrılır. Kendi başına yan etkisi yoktur; kaydetme işlemi `AccessRules` içinde olur.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/realtime/realtime-browser.tsx` — bütün değerlerin ağaç görünümü

Yalnızca yerel durumu (local state) olan bir istemci bileşenidir. `ValueEditor` (bir değer eklemek ya da düzenlemek için diyalog, `../value-editor`) ve `ConfirmDialog` (`@/components/ui/confirm-dialog`) bileşenlerini kullanır.

#### `Node` (tip)
`{ value: unknown, version: number, access: RealtimeAccess }`. Saklanan tek bir değer.

#### `Child` (tip)
Ağaçtaki bir satır: `name` (son parça), `path` (tam path), `paths` (bu adda ve altında bulunan değerlerin sayısı), `node` (tam burada saklanan değer; yalnızca klasörse `null`).

#### `Inline` (tip)
Satır içi düzenleyicinin durumu: `path`, yazılmakta olan `text`, düzenlemenin başladığı `version` ve `bad` (metin geçerli JSON değildi).

#### Sabitler
`refreshMs = 10000`, `maxChildren = 200`, `maxExpanded = 100`, `root = ""`. Aşağıdaki tabloya bakın.

#### `accessStyle`
Erişim seviyesinden küçük etiketin CSS sınıf dizesine giden eşleme. `public` public rengini, `server` server rengini alır; `players` ve `shared` sade etiketi alır.

#### `valueTone(value)`
JavaScript tipine göre bir CSS sınıfı seçer: string, number, boolean, `null`, aksi halde (nesne/dizi) nesne sınıfı. Değer düğmesini renklendirmek için kullanılır.

#### `hasFolder(child)`
`child.paths > (child.node ? 1 : 0)` olduğunda true döner. Çocuğun kendi değeri varsa o 1 sayılır; yani klasör, "altında başka bir şey var" demektir. Ok, silme modu ve genişletme mantığı için kullanılır.

#### `isSimple(value)`
`null` ve nesne olmayanlar (string, number, boolean) için true döner. Nesneler ve diziler basit değildir. Satır içi düzenleme ile diyalog arasındaki seçimi belirler.

#### `RealtimeBrowser({ gameId })`
Ana bileşen. Durum: `levels` (path'ten çocuklara), `open` (açılan path'lerin kümesi), `failed`, `editing` (diyalog hedefi), `inline`, `asking` (silme onayı bekleyen çocuk), `problem` (bir satırın altındaki hata metni), `goal` ("go to" kutusunun metni), `busy`. `openRef`, `open`'ı yansıtır; böylece zamanlayıcının `refresh`'i yeniden oluşturulmadan her zaman en yeni açık kümesini görür; bir `useEffect` onu senkron tutar.

İç fonksiyonlar:

- **`readLevel(path)`** (`gameId` üzerinde useCallback): `GET /api/game/realtime?id=<gameId>&path=<path>`. Yanıt ok değilse `Loading failed with <status>` fırlatır. `children` dizisini döndürür. Çağıranlar: `refresh`, `toggle`, `expandAll`, `goTo`.
- **`refresh()`** (useCallback): kökü ve her açık path'i paralel okur. Tek bir seviyenin hata vermesi boş listeye dönüşür (`.catch(() => [])`); böylece bir kötü seviye sayfayı bozmaz. `levels`'ı yalnızca bu path'lerle tamamen değiştirir (kapalı klasörlerin seviyeleri atılır) ve `failed`'ı temizler. Dıştaki `catch`, `failed`'ı ayarlar. Efekt tarafından (ilk yükleme 0 ms'lik bir timeout ile, sonra her `refreshMs`'te), kayıttan sonra, silmeden sonra ve diyalog bir şeyi değiştirdikten sonra çağrılır. Oyuncuların ya da başka bir sekmenin yaptığı değişiklikler bu yoklama (polling) sayesinde görünür (panel canlı abone olmaz).
- **efekt (the effect)**: ilk timeout'u ve interval'i kurar; bileşen kaldırılınca ya da `refresh` değişince ikisini de temizler.
- **`toggle(path)`**: açıksa, onu ve altındaki her path'i (`item.startsWith(path + "/")`) kaldırır; böylece yeniden açmak sakin olur. Kapalıysa, onu ekler ve seviyesi yüklü değilse `readLevel` ile yükleyip saklar. Not: bu `readLevel` içindeki bir hata burada yakalanmaz (belirsiz: yakalanmamış bir promise reddi olabilir).
- **`expandAll()`**: `busy`'yi ayarlar, sonra kökten başlayarak bir kuyrukla genişlik öncelikli (breadth first) ağaçta gezer. Yüklü seviyeleri yeniden kullanır, eksik olanları yükler, kök olmayan her path'i `next`'e ekler ve klasör olan çocukları kuyruğa alır. `next.size` değeri `maxExpanded`'e (100) ulaştığında durur, çünkü büyük bir oyunun sonu yoktur. Sonra `levels`'ı, `open`'ı ayarlar ve `busy`'yi false yapar. Bir okuma hata fırlatırsa `busy` true kalır (belirsiz: try/finally yok).
- **`goTo(event)`**: "Go to a path" formu. Varsayılan gönderimi engeller, baştaki ve sondaki eğik çizgileri kırpar, `/` ile böler ve her önek (`a`, `a/b`, ...) için seviyeyi yükler, çocukları varsa açar. Yani `config/version` yazmak `config`'i açar ve çocuklarını gösterir.
- **`saveInline()`**: `inline.text`'i `JSON.parse` ile çözümler. Ayrıştırma hatasında `bad` işaretlenir ve `This isn't valid JSON, text needs "quotes".` gösterilir. Aksi halde `{ gameId, path, value, version }` ile `POST /api/game/realtime/set` yapılır. Başarıda inline ve problem temizlenir ve yenileme yapılır. Başarısızlıkta `error` okunur: `version_conflict` için "Something else changed this, press Esc and try again.", `storage_full` için "Your plan has no room left for this.", diğer her şey için "Couldn't save that." gösterilir. Gönderilen `version`, değer bu arada değiştiyse backend'in yazmayı reddetmesini sağlar.
- **`remove(child)`**: `busy`'yi ayarlar. Klasör için, yanıt ok olduğu ve `more` true olduğu sürece tekrar tekrar `/api/game/realtime/delete-tree`'ye post eder (sunucu büyük klasörleri parça parça siler). Düz bir değer için `/api/game/realtime/delete`'e post eder. Sonra `busy` false olur ve yenileme yapılır. Başarısız yanıtlar sessizdir: döngü durur ve yenileme gerçeği gösterir. Dinleyiciler her silmeyi duyar.
- **`startEdit(child)`**: `child.node` yoksa hiçbir şey yapmaz. `problem`'i temizler. Basit değerler `JSON.stringify(value)` ile satır içi girişi açar; nesneler ve diziler `{ name, value, version }` ile `ValueEditor`'ı açar.
- **`renderLevel(path)`**: özyinelemelidir (recursive). Seviye yüklü değilse `null` döndürür. Her çocuk için bir satır çizer: bir ok düğmesi (yalnızca klasörler için), ad (klasörler için bir düğme), değer düğmesi (bir node varsa ve düzenlenmiyorsa gösterilir; metin `JSON.stringify(value)`), düzenleme sırasında satır içi giriş (Enter kaydeder, Escape iptal eder, blur bir `problem` gösterilmedikçe iptal eder, yazmak `bad`'i sıfırlar), kapalı klasörler için bir "N values" sayacı, erişim etiketi ve iki eylem düğmesi: `+` (altına eklemek için diyaloğu `start: "<path>/"` ile açar) ve `×` (`busy` iken devre dışı, `asking`'i ayarlar). Bir problem paragrafı ait olduğu satırın altında görünür ve açık bir klasör iç içe bir `<ul>` çizer. Bir seviyede `maxChildren` (200) ya da daha fazla çocuk varsa "Only the first 200 are shown here." eklenir, çünkü sunucu sayfa boyutu 200'dür (`routes.cpp` içindeki `kMaxPage`); delete-tree parça boyutu `kTreePart` da 200'dür.

Döndürülen JSX: bir arama formu (go-to kutusu), "Expand all" (`busy` iken devre dışı), "Collapse" (`setOpen(new Set())`), "+ Add value" (`setEditing({ start: "" })`); kök boşken "Nothing here yet. Add a value like config/version." boş durum metni; `<ul aria-label="Values">` ağacı; `failed` iken bir hata satırı; `editing` ayarlıyken `ValueEditor` (`endpoint="/api/game/realtime"`, `target={{ gameId }}`, `field="path"`); ve `asking` ayarlıyken `ConfirmDialog`. Diyalog metni, bir klasör için gidecek değer sayısını (`toLocaleString("en-US")`, tekil ya da çoğul) ya da tek bir değerin geri gelemeyeceğini ve her dinleyicinin bunu duyacağını söyler. Düzenleyicinin `onChanged`'ı, yeni değerin başlangıç path'inin her parçasını açar (böylece göz önünde olur), `openRef`'i hemen günceller ve 0 ms'lik bir timeout sonrası yeniler.

## Ayarlar, sabitler ve sınırlar
| ad | değer | anlamı |
|---|---|---|
| `refreshMs` | 10000 | Ağaç, açılan tüm seviyeleri her 10 saniyede bir yeniden yükler |
| `maxChildren` | 200 | Sunucu bir seviyede en fazla bu kadar çocuk döndürür; arayüz bu boyutta uyarır |
| `maxExpanded` | 100 | "Expand all" 100 açılan klasörden sonra durur |
| `root` | `""` | Üst seviyenin path'i |
| default access | `defaultAccess ?? "public"` | Hiçbir path kuralı eşleşmediğinde yedek seviye |
| new rule level | `"players"` | Yeni bir path kuralının başlangıç seviyesi |
| access levels | public, players, shared, server | Bir oyun istemcisinden kimin okuyup yazabileceği |

## Dikkat edilecek yerler
- `refresh`, kapalı klasörlerin seviyelerini atar ve her seferinde `levels`'ı sıfırdan kurar. Henüz `openRef` içinde olmayan bir seviyeyi yükleyen bir `toggle`, daha önce başlamış bir yenileme tarafından ezilebilir.
- `openRef` yalnızca bir efektte güncellenir; tek istisna düzenleyicinin `onChanged`'ıdır, orada elle ayarlanır ki hemen yapılan yenileme yeni klasörleri görsün.
- Satır içi `onBlur`, bir `problem` yoksa düzenleyiciyi temizler; böylece hata Esc'ye kadar görünür kalır.
- Değerler JSON olarak gösterilir ve yazılır: bir string tırnak ister.
- Sürüm çakışması (version conflict) birleştirilmez: kullanıcının Esc'ye basıp yeniden denemesi gerekir.
- Bir klasörü silmek altındaki her şeyi kaldırır ve geri alınamaz. `delete-tree` döngüsünün üst sınırı ve hata mesajı yoktur.
- `toggle`, `expandAll`, `goTo` okuma hatalarını yakalamaz (yukarıya bakın).
- Sayılar ve 200 sınırı bu dosya tarafından değil, sunucu route'u tarafından belirlenir.
- Kurallar: en yakın path kuralı kazanır; bir kural kendi path'inin altındaki her şeyi kapsar.

## Nasıl değiştirilir
1. **Ağacın yenilenme sıklığını değiştirmek**: `realtime-browser.tsx` içindeki `refreshMs`'i düzenleyin.
2. **Yeni bir erişim seviyesi eklemek**: `@/lib/auth` içindeki `RealtimeAccess`'e, `@/lib/modules` içindeki `realtimeAccess`'e ve `realtime-browser.tsx` içindeki `accessStyle`'a ekleyin (tip bir `Record`'dur, bu yüzden TypeScript bunu zorunlu kılar). Backend de bunu kabul etmelidir.
3. **Bir satır eylemi eklemek (örneğin path'i kopyalama)**: `renderLevel` içinde `treeActions` span'ının içine bir düğme ekleyin ve `startEdit`'in yanına bir işleyici (handler) yazın.
4. **200'den fazla çocuk göstermek**: sınır sunucudadır; önce orada yükseltin, sonra uyarı eşleşsin diye buradaki `maxChildren`'ı değiştirin.
5. **Sayfa metnini ya da başlığı değiştirmek**: `page.tsx` (`metadata` ve alt başlık).
