# frontend-dashboard-game-worlds — bölüm 1: oyun panelinin Worlds sayfaları

## Bu bölüm nedir

Ansekai oyunlar için bir backend'dir. Bir **oyunun (game)** **odaları (rooms)** vardır (canlı maçlar) ve bir oda bir **oda şablonundan (room template)** açılır. **Dünya (world)**, bir seviyenin hareketsiz "çarpışma" yapısıdır: zeminler, duvarlar, arazi, rampalar. Bir oda şablonu odalarını bir dünya ile açabilir ve sunucu, senkronize bir nesnenin ("sync" nesnesi, bkz. AnsekaiSync) her hareketini bu dünyaya karşı kontrol eder. **Dashboard** (panel de denir), geliştiricinin oyunu yönettiği bu Next.js web uygulamasıdır.

Bu bölüm, panelin `/dashboard/games/[gameId]/worlds` altındaki Worlds alanıdır. İki ekranı vardır:

1. **Liste** (`worlds/page.tsx` + `world-list.tsx`): oyunun tüm dünyaları ve bir "New world" (Yeni dünya) penceresi.
2. **Dünya sayfası** (`worlds/[worldId]/...`): ya bir **görüntüleyici (viewer)** (Unity veya Godot'tan dışa aktarılmış dünyalar için salt okunur 3B çizim, "kilitli" (locked) denir) ya da bir **düzenleyici (editor)** (panelde yapılan dünyalar için). Düzenleyicide kutu, küre, kapsül ve silindir eklenebilir, gizmo ile (3B görünümdeki küçük oklar) taşınabilir, sayı yazılabilir, geri al/yinele (undo/redo) yapılabilir ve yeni bir **sürüm (version)** kaydedilebilir.

Her kayıt dünyanın yeni bir sürümünü oluşturur (v1, v2, ...). Dünya dosyası, `@/lib/world-file` tarafından okunan ve yazılan ikili (binary) bir formattır (`readWorld`, `writeWorld`); bu kütüphane bu parçanın içinde değildir. Tüm sunucu işleri `/api/game/world...` altındaki Next API route'larından geçer (bunlar da bu parçada değildir). Çizim three.js ile yapılır; `import()` ile tembel (lazy) yüklenir, yani yalnızca bu sayfalarda indirilir.

## Baştan sona nasıl çalışır

```
worlds/page.tsx  --> getGame() (redirect if none) --> <WorldList>
   WorldList: GET /api/game/worlds?id=  -> cards
              "New world" dialog -> POST /api/game/worlds/create -> router.push(worlds/<id>)

worlds/[worldId]/page.tsx --> <WorldViewer>
   WorldViewer: GET /api/game/world?id=&worldId=  (redirect to list on failure)
     world.locked?
       yes -> <WorldScene url=.../api/game/world/file?...&version=N>   (read only, 3D lines)
       no  -> <WorldEditor>   (children = Templates / Versions / Delete cards)
                 GET file of opened version -> readWorld -> fromBody -> Shape[]
                 <EditorScene shapes selected mode ...>  (three.js, gizmo)
                 Save: shapes.map(toBody) -> writeWorld -> base64 -> POST /api/game/worlds/save
                       -> onSaved(version) -> viewer refetches the world
```

Düzenleyicide veri bir döngü içinde akar. `WorldEditor` durumu (state) tutar (`shapes`, `selected`, geçmiş). `EditorScene` yalnızca bu durumu çizer ve kullanıcı eylemlerini geri bildirir (`onPick`, `onMoved`). Gizmo sürüklemesi bitince `EditorScene` `onMoved(id, change)` çağırır, `WorldEditor.change` yeni bir şekil listesi üretir, `commit` bunu geçmişe koyar, React yeniden çizer ve `EditorScene` three.js nesnelerini eşitler.

## Dosyalar

### `worlds/page.tsx` — liste için sunucu sayfası

Bir Next.js sunucu bileşeni (server component). Sayfa başlığını ayarlar, başlığı ve `WorldList` bileşenini çizer.

#### `metadata`
Başlık "Worlds · Ansekai".

#### `Worlds({ params })` (async, özel)
`params`'ı bekler (bu Next sürümünde bir Promise), `@/lib/auth` içinden `getGame(gameId)` çağırır. Oyun yoksa (bulunamadı ya da sizin değil) `redirect("/dashboard")` yapar. Aksi halde başlığı, dünyaların ne olduğunu anlatan bir alt başlığı ve `<WorldList gameId={game.id} />` bileşenini çizer.

#### `WorldsPage` (varsayılan export)
Route bileşeni. `params` okuması asenkron olduğu için `Worlds`'ü, `null` yedekli (fallback) bir `Suspense` içine sarar. Yalnızca Next tarafından çağrılır.

### `worlds/world-list.tsx` — dünyaların istemci listesi ve "New world" penceresi

`"use client"` ile işaretlidir. Ayrıca diğer dosyaların kullandığı ortak yardımcıları export eder: `World`, `engineLabels`, `bytes`. Rooms alanındaki `world-settings.tsx` `World` tipini, `world-viewer.tsx` ise `bytes`, `engineLabels` ve `World`'ü import eder.

#### `World` (tip)
Listenin bir satırı: `id`, `name`, `engine` (`"panel" | "unity" | "godot"`), `locked` (dışa aktarılmış dünyalar için true), `version` (en yeni; 0 boş demektir), `updatedAt` ve `size`, `bodies`, `triangles` (henüz sürüm yoksa her biri `null` olabilir).

#### `Limits` (özel tip)
`{ worlds, bytes, fileSize }`, sunucu tarafından liste yanıtında gönderilir. Yalnızca `worlds` ve `bytes` gösterilir; `fileSize` okunur ama burada kullanılmaz.

#### `engineLabels`
Motor kimliğinden (engine id) görüntülenecek etikete bir harita: Panel, Unity, Godot. Liste kartlarında ve görüntüleyicide kullanılır.

#### `problems` (özel)
Create çağrısının sunucu hata kodlarını metne eşler: `name_taken`, `invalid_name`, `too_many_worlds` (mesaj oyun başına 20 dünya der; bu sayı metne sabit yazılmıştır, gerçek sınır sunucudan gelir).

#### `bytes(count)`
Bayt sayısını biçimlendirir: 1 MB veya üstü "N MB" verir (tam sayı değilse bir ondalık), daha küçüğü "N KB" verir (en az 1 KB). Saf (pure) fonksiyon. Liste ve görüntüleyici tarafından çağrılır.

#### `WorldList({ gameId })`
İstemci bileşeni. Durum: `worlds` (yüklenirken null), kullanılan `used` bayt, `limits`, `name`, `pending`, `problem`. Bir `ref`, `<dialog>` öğesini tutar.
- Mount olduğunda (ve `gameId` değiştiğinde) `/api/game/worlds?id=<gameId>` adresine GET atar ve `worlds`, `bytes`, `limits` değerlerini saklar. Yanıt ok değilse sessizce hiçbir şey göstermez (hata metni yok).
- "X of N worlds, A of B kept" (N dünyadan X'i, B'den A kadarı saklı) ipucu satırını ve Unity/Godot dışa aktarımlarının kilitli olduğuna dair bir hatırlatmayı gösterir.
- Dünya yoksa: "No world yet" (Henüz dünya yok) kartı, bir "+ New world" düğmesi ve Unity ya da Godot'tan dışa aktarma yönergeleri ("Ansekai -> Export scene"; yazabilen bir deploy key yeterlidir).
- Dünya varsa: kartlardan oluşan bir ızgara. Her kart dünya sayfasına bağlanır ve renkli bir harf (`toneOf(name)`), adı, "Empty" (Boş) ya da `v<version>`, ayrıca body sayısı, üçgen sayısı, boyut, bir alt satır ("From Unity · locked" ya da "Made here", artı `timeAgo`) ve bir "View" bağlantısı gösterir. Son kutucuk pencereyi açar.
- `create(event)` (iç fonksiyon): form gönderimini engeller, `pending`'i ayarlar, `/api/game/worlds/create` adresine `{ gameId, name: name.trim() }` JSON'unu POST eder. Başarısızlıkta `problems[error]` ya da genel bir metin gösterir. Başarıda yeni dünya sayfasına `router.push` yapar (yeni dünya kilitli olmadığı için sayfa düzenleyiciyi açar). Pencere, sayfadan ayrılınca kapanır.
- Pencere yerel `<dialog>` öğesini kullanır: açmak için `showModal()`, Cancel'da `close()`; `onClose` problemi temizler. Girdinin `maxLength={64}` değeri vardır. "Make it" düğmesi, `pending` iken ya da ad boşken devre dışıdır.
- Uç durum: ad alanı başarısız denemeden sonra temizlenmez; başarıdan sonra da temizlenmez, ama sayfa zaten değişir.

### `worlds/[worldId]/page.tsx` — tek bir dünyanın sunucu sayfası

#### `metadata`
Başlık "World · Ansekai".

#### `Viewer({ params })` (async, özel)
`params`'ı bekler, `<WorldViewer key={worldId} gameId worldId />` çizer. `key`, dünya kimliği değişince React'in tüm görüntüleyiciyi (ve durumunu) baştan kurmasını sağlar.

#### `WorldPage` (varsayılan export)
`Viewer`'ı `Suspense` içine sarar (null fallback). Route için üretilmiş `PageProps` tipini kullanır.

### `worlds/[worldId]/shapes.ts` — düzenleyicinin şekil modeli ve dosya gövdesiyle dönüşümü

Saf TypeScript, React yok. Düzenleyici dereceyle ve kapsülün tam yüksekliğiyle düşünür. Dosya formatı, sunucu gibi, quaternion'larla ve "düz kısmın yarısı" ile düşünür. Bu dosya ikisi arasında dönüşüm yapar.

#### `Vec`
`[number, number, number]`.

#### `Kind`, `Motion`
`Kind` = `"box" | "sphere" | "capsule" | "cylinder"`. `Motion` = `"still" | "dynamic" | "kinematic"`. Still (hareketsiz) bir duvardır. Dynamic (dinamik), her odada fizik tarafından itilip kakılır. Kinematic (kinematik) yalnızca odanın kodu tarafından hareket ettirilir (kapı gibi).

#### `Shape`
Düzenleyicideki bir şekil: `id` (yalnızca düzenleyicide, kaydedilmez), `name`, `kind`, `position`, `turn` (x, y, z etrafında derece), `size` (kutular kullanır), `radius` (kutu olmayanlar), `height` (kapsül veya silindir, uçtan uca), `motion`, `key` (oda kodunun hareketli bir nesneyi bulmak için kullandığı ad) ve `mass`. Her şekil, türünün yok saydığı alanlar dahil tüm alanları taşır, böylece hiçbir şeyi değiştirmemek hiçbir şeyi kaybettirmez.

#### `maxObjects` = 256
Bir dünyada hareket eden (dynamic veya kinematic) en fazla şekil sayısı. `world-editor.tsx` içinde kontrol edilir (`setMotion`, `duplicate`).

#### `keyPattern`
`/^[A-Za-z0-9_-]{1,64}$/`. Geçerli key: 1 ila 64 harf, rakam, `-`, `_`.

#### `radians`, `degrees` (özel)
Birim dönüşümü. `degrees` ayrıca 2 ondalığa yuvarlar.

#### `quaternion([x, y, z])` (özel)
Derece cinsinden Euler açılarını (sıra önce x, sonra y, sonra z; three.js "XYZ" ile aynı) `[x, y, z, w]` quaternion'una çevirir. `toBody` tarafından kullanılır.

#### `euler([x, y, z, w])` (özel)
Tersi: quaternion'dan dereceye. Bazı matris girdilerini kurar, `asin`'den önce `m13`'ü -1..1 aralığına sıkıştırır (clamp) ve gimbal lock durumunu (`|m13|` neredeyse 1 olduğunda) z'yi 0 yaparak ele alır. `fromBody` tarafından kullanılır. 2 ondalığa yuvarlandığı için gidiş-dönüşte küçük farklar olabilir.

#### `toBody(shape)`
Şekilden `WorldBody`'ye (dosyanın kaydı). Kutu: `halfExtents` = size / 2. Küre: `radius`. Kapsül: `halfHeight = max(height/2 - radius, 0.01)` (düz kısmın yarısı). Silindir: `halfHeight = height / 2`. `motion`, `key`, `mass` alanlarını yalnızca hareketsiz değilse ekler. Kaydederken çağrılır (`shapes.map(toBody)`).

#### `fromBody(body, id)`
`WorldBody`'den `Shape`'e; düzenleyicinin düzenleyemediği şekiller (convex, mesh, heightfield) için `null`. Yorum, panel dünyasında bunların hiç olmadığını söyler. Eksik `motion` "still", eksik `key` "", eksik `mass` 1 demektir. Kapsül `height = (halfHeight + radius) * 2`. Uç durum: başka yerde yapılmış bir dosyada bu tür şekiller olsaydı, düzenleyicideki `flatMap(... ?? [])` bunları sessizce atar ve kaydetmek onları kaybettirirdi.

#### `newKey()`
6 rastgele bayttan (`crypto.getRandomValues`) 12 karakterlik rastgele hex dizgisi. Yeni hareketli şekiller ve kopyalar için kullanılır.

#### `presets`
Ekleme çubuğunun sunduğu şeylerin listesi: Box, Sphere, Capsule, Cylinder, Ramp. Her birinin `id`, `label` ve kamera hedefinde `[x, _, z]` zeminde duran bir şekil döndüren (`id` ve `name` olmadan) `make(at)` fonksiyonu vardır. Kutu y 0.5, küre y 0.5 yarıçap 0.5, kapsül y 0.9 yarıçap 0.4 yükseklik 1.8, silindir y 1 yarıçap 0.5 yükseklik 2, rampa ise y 0.8'de x etrafında -15 derece döndürülmüş 4x0.4x6 bir kutudur. Hepsi "still" başlar, mass 1. Preset `id`'si aynı zamanda ad tabanı olarak kullanılır.

#### `nextName(shapes, base)`
"Base 1", "Base 2", ... döndürür; hiçbir şekil tarafından kullanılmayan ilkini. Ekleme ve kopyalama tarafından kullanılır.

### `worlds/[worldId]/editor-scene.tsx` — düzenleyicinin 3B sahnesi (three.js)

İstemci bileşeni. Şekilleri kenar çizgileri olarak çizer, tıklayarak seçmeyi sağlar ve seçilen şekle bir `TransformControls` gizmosu bağlar. Şekillerin sahibi değildir; onları props olarak alır.

#### Renk sabitleri
`lineColor` 0xc9c3e6 (hareketsiz çizgiler), `movingColor` 0x9b8cff (hareketli şekiller, marka rengi), `pickedColor` 0xffffff (seçili şeklin çizgileri).

#### `Mode`
`"translate" | "rotate" | "scale"`, gizmo aracı. Export edilir, düzenleyici kullanır.

#### `SceneApi`
Araç çubuğunun sahneden isteyebildikleri: `target()` (kameranın baktığı yer; yeni şekil oraya konur) ve `look("perspective" | "top")`.

#### `Props` (özel tip)
`shapes`, `selected`, `mode`, `snapMove`, `snapTurn`, `onApi`, `onPick`, `onMoved`.

#### `Three`, `Drawn` (özel tipler)
`Three`, tembel yüklenen three modülünün tipidir. `Drawn` = `{ group, signature }`: sahnedeki grup ve neyden kurulduğunu anlatan bir dizgi.

#### `toDegrees(value)`, `round(value)` (özel)
Radyandan 2 ondalığa yuvarlanmış dereceye; ve düz 2 ondalığa yuvarlama. Gizmo sonucunu geri okurken kullanılır.

#### `build(THREE, shape, picked)` (özel)
Şekil için geometriyi üretir (kutu, 16x10 küre, düz kısmı `max(height - 2*radius, 0.01)` olan kapsül, 16 kenarlı silindir), sonra iki çocuklu bir `Group` kurar: 0. çocuk kenar çizgileridir (`EdgesGeometry`'nin `LineSegments`'i), 1. çocuk tıklama algılama için kullanılan görünmez bir `Mesh`'tir (seçiliyken opaklık 0.18, değilse 0, `depthWrite: false`). `group.userData.id` = şekil kimliği. Renk: seçiliyse beyaz, hareketliyse marka rengi, değilse açık renk. Çocukların sırası önemlidir: tıklama kodu `children[1]`'i okur.

#### `dispose(group)` (özel)
Grubu gezer ve geometri ile materyali serbest bırakır (GPU belleği). Bir grup bırakıldığında mutlaka çağrılmalıdır.

#### `EditorScene(props)`
Bileşen. Şu ref'leri tutar: `host` (div), `three` (yüklenen modül, sahne, gizmo ve çizilmiş grupların bir `Map`'i) ve `handlers` (en yeni callback'ler ve şekiller). Bağımlılığı olmayan küçük bir effect `handlers`'ı her render'da yeniler, çünkü three.js dinleyicileri bir kez oluşturulur ve aksi halde eski değerleri görürdü.

Effect 1 (bir kez çalışır, `[]`): asenkron kurulum.
- three, `OrbitControls`, `TransformControls`'ı paralel yükler. Bileşen o sırada zaten unmount olduysa (`stopped`) çıkar.
- Renderer (antialias, piksel oranı en fazla 2, temizleme rengi 0x17151f), sahne, perspektif kamera (fov 50), orbit kontrolleri (damping açık), gizmo, y=0'ın hemen altında 80x80 bir ızgara ve bir raycaster oluşturur.
- Gizmo `dragging-changed`: sürüklerken orbit'i kapatır. Sürükleme bitince nesnenin konumunu, dönüşünü (`toDegrees` ile çevrilmiş) ve ölçeğini okur ve bir `change` kurar. Ölçek 1 değilse ölçek "pişirilir" (baked): kutunun `size`'ı eksen eksen çarpılır, `radius` x ve z'nin büyüğüyle (küre için y ile de) çarpılır, `height` y ile çarpılır; sonra nesne ölçeği 1'e sıfırlanır. `onMoved(id, change)` çağırır. Ölçeğin mutlak değerleri kullanılır, böylece ayna (mirror) negatif boyut vermez.
- Tıklayarak seçme: `pointerdown` noktayı kaydeder; `pointerup` yalnızca sol tuşsa, gizmo sürüklenmediyse ve işaretçi 4 px veya daha az hareket ettiyse seçer. Görünmez body'lere raycast yapar ve `onPick(id)` ya da boş alan için `onPick(null)` çağırır.
- `onApi({ target, look })` çağırır. `target` orbit hedefini x, 0, z olarak verir (yuvarlanmış). `look` kamerayı, mevcut mesafede (en az 5), üstten görünüme (tam yukarıdan; bozuk bir yukarı vektörü olmasın diye çok küçük bir z kaymasıyla) ya da açılı görünüme taşır.
- Yeniden boyutlandırma: bir `ResizeObserver` renderer boyutunu ve kamera en-boy oranını ayarlar. Bir animasyon döngüsü orbit'i günceller ve çizer.
- Durumu `three.current` içine saklar, `setReady(true)`.
- Başlangıç kamerası: ilk şekillerin sınır kutusu (bounding box) hedefi ve mesafeyi belirler (yarıçap en az 6), böylece hepsi sığar.
- Temizlik (unmount'ta da): gözlemciyi keser, döngüyü durdurur, gizmo ve orbit'i ayırıp serbest bırakır, çizilmiş her grubu dispose eder, `onApi(null)` çağırır, renderer'ı dispose eder, bağlam kaybını (context loss) zorlar ve canvas'ı kaldırır.
- Herhangi bir hatada: `problem` = "The editor couldn't start, WebGL may be off in this browser." (Düzenleyici başlatılamadı, bu tarayıcıda WebGL kapalı olabilir.)

Effect 2 (`[ready, shapes, selected]`): sahneyi şekillerle eşitler. Her şekil için bir `signature` hesaplar = kind, size, radius, height, motion, picked'in JSON'u. İmza değiştiyse (ya da şekil yeniyse) yeni bir grup kurar, eskisini kaldırıp dispose eder (gizmo ondaysa önce ayırır). Sonra konumu ve dönüşü her seferinde ayarlar (derece radyana, sıra "XYZ"), böylece salt bir taşıma geometriyi yeniden kurmaz. Kaldırılan şekillerin grupları kaldırılır ve dispose edilir. Son olarak gizmo seçili gruba bağlanır ya da ayrılır.

Effect 3 (`[ready, mode, snapMove, snapTurn]`): gizmo modunu ayarlar; uzay translate için "world", rotate ve scale için "local"; yapışmalar (snap): öteleme 0.5 m, dönüş 15 derece (PI/12), ölçek 0.25 (ölçek snap'i `snapMove`'u izler).

Bir `div` (`styles.worldScene`) çizer, gerekirse bir hata paragrafıyla. Yalnızca `WorldEditor` tarafından kullanılır.

Uç durum: seçili şekil seçim değişince yeniden kurulur (`picked` imzada olduğu için); gizmo sonradan yeniden bağlanır.

### `worlds/[worldId]/world-scene.tsx` — bir dünya dosyasının salt okunur 3B görünümü

Kilitli (dışa aktarılmış) dünyalar için istemci bileşeni. Dosyayı çeker, ayrıştırır ve her şeyi kenar çizgileri olarak çizer.

#### `lineColor`, `movingColor`
Düzenleyiciyle aynı renkler.

#### `WorldScene({ url, onBodies })`
Tek bir effect (`[url, onBodies]`). three, `OrbitControls`, `ConvexGeometry` yükler, `url`'yi çeker. Yanıt ok değilse: "The file of this version couldn't be read." (Bu sürümün dosyası okunamadı.) `readWorld` ile ayrıştırır, `onBodies(bodies)` çağırır (görüntüleyici bunları sayar). Her body için türüne göre bir geometri kurar:
- kutu, küre, kapsül (düz kısım `halfHeight * 2`), silindir;
- convex: düz `points` dizisinden noktalar `ConvexGeometry`'ye;
- mesh: `vertices` ve `indices` tamponları, normaller hesaplanır;
- heightfield: `size x size` bir ızgara, konum x = sütun * scale x, y = örnek * scale y, z = satır * scale z, hücre başına iki üçgen.
Sonra yalnızca kenarlar (`EdgesGeometry`, eşik 1 derece, böylece düz köşegenler gizlenir), `body.motion`'a göre renk, body'den konum ve quaternion, ad `userData` içinde. Bir ızgara en alçak noktanın altına yerleştirilir; kamera sınır kutusundan yerleştirilir. Yeniden boyutlandırma gözlemcisi ve animasyon döngüsü düzenleyicideki gibidir. Temizlik her şeyi dispose eder. Hatalar "This world couldn't be drawn." (Bu dünya çizilemedi.) verir.
Çağıranlar: `WorldViewer`, `key={shown}` ile; böylece gösterilen sürüm değişince yeniden kurulur. Uç durum: `onBodies` kararlı (stable) olmalıdır (görüntüleyici `useCallback` kullanır), yoksa effect her render'da yeniden çalışırdı.

### `worlds/[worldId]/world-editor.tsx` — düzenleyici ekranı (araç çubuğu, yan panel, geçmiş, kaydetme)

#### `Props` (özel)
`gameId`, `worldId`, `name`, `version` (en yeni; sonraki kayıt `version+1`), `opened` (`{ version, token }`: başlanacak sürüm; yeni bir token yeniden açar), `onSaved`, `onDirty`, `children` (düzenleyicinin kendi kartlarının altındaki kartlar: şablonlar, sürümler, silme).

#### `modes`
Kısayol tuşlu üç araç: Move W, Turn E, Size R.

#### `motions`, `motionHints`
Segmentli kontrol için etiketler ve her hareket türü için bir cümle (still = duvar; dynamic = düşer ve itilir; kinematic = yalnızca oda kodu hareket ettirir).

#### `saveErrors`
`worlds_full` (oyun başına 512 MB), `world_locked`, `world_not_found`, `rate_limited` (saatte 120 kayıt), `disk_full` ve `game_locked` için metinler.

#### `NumberField({ label, value, min, onCommit })`
Bir sayı için metin girdisi. Kendi metnini tutar. Blur ya da Enter'da ayrıştırır; boş, sonlu olmayan ya da `min`'in altındaysa metni eski değere sıfırlar; değişmiş geçerli bir sayı 3 ondalığa yuvarlanarak `onCommit` çağırır. Üstü ona değeri içeren bir `key` verir, böylece yeni bir değer onu yeniden başlatır.

#### `Triple({ label, value, min, onCommit })`
X, Y, Z için üç `NumberField`. Bir eksenin commit'i, `onCommit`'i yeni bir vektörle çağırır.

#### `base64(bytes)` (özel)
Baytları 0x8000'lik dilimlerle base64'e çevirir, böylece `String.fromCharCode(...)` yığını (stack) taşırmaz.

#### `WorldEditor(props)`
Durum: `shapes`, `selected`, `mode`, `snapMove`, `snapTurn`, `view`, `loadedFor` (yüklenen sürümün token'ı), `dirty`, `saving`, `notice`, `problem`. Ref'ler: `api` (sahne API'si), `history` (`{ steps, at }`), `ids` (sonraki şekil kimliği).
- `onApi`: sahne API'sini saklar.
- `dirty` üzerindeki effect: `onDirty` çağırır.
- Yükleme effect'i (bağımlılıklar: game, world, `opened.version`, `opened.token`): bir sürüm ayarlıysa `/api/game/world/file?id=&worldId=&version=` adresine GET atar, `readWorld` ile ayrıştırır, `fromBody` ile dönüştürür (desteklenmeyen şekiller atılır). Başarısızlık: "The file of this version couldn't be read." Sonra geçmişi bu başlangıca sıfırlar, seçimi, dirty'yi ve problemi temizler ve `loadedFor`'u ayarlar. Bir `stopped` bayrağı geç gelen yanıtları yok sayar.
- `commit(next)`: geçmiş adımı. Mevcut adımdan sonrakileri atar, ekler, yalnızca son 200'ü tutar, shapes'i ayarlar, dirty işaretler, notice'i temizler.
- `travel(by)`: geri al (-1) ya da yinele (+1); işaretçiyi taşır, shapes'i ayarlar, şekil artık yoksa seçimi bırakır, dirty işaretler.
- `change(id, patch)`: bir şeklin yamalandığı (patch) commit. Sahneye `onMoved` olarak da verilir.
- `add(preset)`: kamera hedefinde (ya da orijinde) bir şekil yapar, yeni bir id, `nextName` ile, commit eder ve seçer. Not: presetler hareketsiz olduğu için `maxObjects`'i kontrol etmez.
- `remove()`: seçili şekli siler.
- `duplicate()`: seçili şekli x boyunca 1 m kopyalar, yeni id, adın sonundaki sayı atılıp `nextName` uygulanır ve hareketliyse yeni bir key. 256 hareketli sınırı aşılacaksa hiçbir şey yapmaz.
- `save()`: zaten kaydediyorsa yok sayar. `/api/game/worlds/save` adresine `{ gameId, worldId, file }` POST eder (`writeWorld(shapes.map(toBody))`'nin base64'ü). Hatalar: `invalid_world` sunucunun mesajını gösterir; diğerleri `saveErrors` kullanır. Başarı: dirty değil, "Saved as vN" (vN olarak kaydedildi) ya da "Nothing changed" (Değişen bir şey yok) bildirimi (`body.unchanged` olduğunda), sonra `onSaved(version)`.
- Klavye effect'i: Ctrl/Cmd+S kaydeder (yazarken bile), geri kalanlar input ya da textarea'da yazılırken yok sayılır: Ctrl+Z geri al, Ctrl+Shift+Z ya da Ctrl+Y yinele, Ctrl+D kopyala, Delete/Backspace sil, W/E/R araç seçimi. Kombinasyonlar için tarayıcının varsayılan eylemi iptal edilir.
- Sayfadan ayrılma (before-unload) effect'i: dirty iken tarayıcıdan ayrılmayı onaylamasını ister.
- `setMotion(motion)`: hareket türünü değiştirir; 257. hareketli şekil olacaksa reddeder (bir problem gösterir); bir key sağlar (eskisini korur ya da yenisini üretir).
- `setKey(key)`: `keyPattern` ile doğrular, başka hiçbir hareketli şeklin kullanmadığını kontrol eder, sonra commit eder.
Çizim: üst çubuk (geri bağlantısı, ad, durum metni "Not saved yet" / notice / "Made here · vN", geri al, yinele, "Save as v(version+1)" etiketli bir düğme; kaydederken, yüklenmemişken ya da dirty değilken devre dışı); bir araç çubuğu (preset ekleme, tuşlu araçlar, "Snap 0.5 m" ve "15°" snap'leri, Perspective / Top görünümü); yüklendiğinde `EditorScene` (`opened.token` ile anahtarlı, yani yeniden açmak sahneyi yeniden kurar); boşken bir ipucu. Yan panel: problem kutusu; seçili şeklin kartı (ad, konum, dönüş, size ya da radius/height, motion, key, dynamic için mass, `world:object("key")` ile ilgili bir ipucu, Duplicate, Delete); aksi halde bir yardım kartı; sayılarla birlikte şekillerin "In this world" (Bu dünyada) listesi; sonra `children`.
Çağıranlar: yalnızca `WorldViewer`. Tuzaklar: mass commit'te 100000 ile sınırlanır; ad girdisi yalnızca boş değilse ve değiştiyse blur'da commit eder.

### `worlds/[worldId]/world-viewer.tsx` — bir dünyayı yükler ve düzenleyici ya da salt okunur görünümü seçer

#### `Version`, `Detail` (özel tipler)
`Version`: `version`, `size`, `bodies`, `triangles`, `source` (engine, version, scene) ve `createdAt`. `Detail`: bir `World` artı `versions` ve `templates` (bu dünyayı kullanan oda şablonları ve `liveVersion` değerleri).

#### `shapeNames`
Gösterge (legend) sayıları için görüntülenen adlar: boxes, spheres, capsules, cylinders, convex hulls, meshes, terrain, moving objects.

#### `WorldViewer({ gameId, worldId })`
Durum: `world`, `shown` (gösterilen sürüm), `counts`, `asking` (silme penceresi), `problem`, `opened` (düzenleyici için sürüm ve token), `dirty`.
- `fetchWorld` (bir `useCallback`): `/api/game/world?id=&worldId=` adresine GET atar; ok değilse listeye `router.replace` yapar ve null döndürür.
- Mount effect'i: dünyayı yükler; gösterilen ve açılan sürüm en yenisidir (sürüm 0 ise null).
- `saved(version)`: kayıttan sonra o sürümü gösterir ve yeniden çeker (düzenleyici kendi durumunu korur).
- `counted(bodies)`: body'leri türe göre sayar, `motion` taşıyan her body için "moving". `WorldScene`'e verilir.
- `remove()`: `/api/game/worlds/delete` adresine POST eder. `world_in_use` hangi şablonların kullandığını gösterir; diğer hatalar "The world couldn't be deleted." (Dünya silinemedi.) verir. Başarıda `router.push` ile listeye gider. `problem` metni Delete kartında gösterilir.
- Dünya ve `opened` olana kadar hiçbir şey çizmez.
- `cards`: Templates kartı (rooms'a bağlantılar, "rooms open with vN", şablonun canlı sürümü dünyadan eskiyse bir "Behind" etiketi), Versions kartı (her sürüm zamanıyla; ekrandaki sürüm bir etiket alır, kilitli dünyalar için "Shown", düzenlenebilir olanlar için "Open"; diğer her sürüm için kilitli dünyalarda bir "Show" düğmesi, düzenlenebilir dünyalarda o sürümü düzenleyicide açan ve `dirty` iken devre dışı olan bir "Open" düğmesi var) ve bir `ConfirmDialog` ile Delete kartı.
- Dünya kilitli değilse: `cards` çocuk olarak `WorldEditor` döndürür. Kilitliyse salt okunur yerleşimi döndürür: gösterilen sürüm için `WorldScene` (ya da "This world has no shapes yet" — Bu dünyada henüz şekil yok) ve bodies, triangles, size, kaynak sahne ve göstergeyle bir yan panel.
Uç durum: eski bir sürümü açıp kaydetmek onu en yeni sürüm yapar.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `maxObjects` (shapes.ts) | 256 | Bir dünyadaki en fazla hareketli şekil |
| `keyPattern` | `^[A-Za-z0-9_-]{1,64}$` | Hareketli bir şeklin geçerli key'i |
| History length (`commit`) | 200 adım | Geri alma derinliği |
| Snap move | 0.5 m (ölçek snap'i 0.25) | Açıkken gizmo yapışması |
| Snap turn | 15 derece | Gizmo dönüş yapışması |
| Click tolerance | 4 px | Tıklama sayılması için en fazla işaretçi hareketi |
| Mass cap | 100000 kg | Yazılabilecek en büyük kütle |
| Minimums | size 0.01, radius 0.01, height 0.02, mass 0.01 | Sayı alanları bunun altını reddeder |
| Name length | 64 (dünya), 128 (şekil) | Girdi `maxLength` |
| Key length | 64 | Girdi `maxLength` |
| Grid | 80 x 80 | Düzenleyici zemin ızgarası |
| Pixel ratio | en fazla 2 | Renderer |
| Worlds per game / total bytes | sunucudan (metin 20 ve 512 MB der) | Sınırlar |

## Isıran şeyler

- Şeklin `id`'si yalnızca düzenleyicide vardır; kaydetmek onu atar, yüklemek yeni id'ler üretir.
- Kapsül yüksekliği: düzenleyici tam yüksekliği saklar, dosya düz kısmın yarısını saklar; `toBody` ve `fromBody` birbirinin ve sunucunun aynası olarak kalmalıdır.
- `fromBody`, convex, mesh ve heightfield için null döndürür; bu yüzden böyle şekiller düzenlenebilir bir dünyada kaybolur.
- `EditorScene` içinde tıklama gövdesi grubun `children[1]`'i olarak kalmalıdır.
- Bir kez oluşturulan dinleyiciler en yeni props'u `handlers` ref'i üzerinden okur; effect 1 içinde props'u doğrudan yakalamayın.
- Gizmo ölçeği size/radius/height içine pişirilir ve 1'e sıfırlanır; yeni bir tür eklerseniz o kodu güncelleyin.
- Kaldırılan grupları her zaman `dispose` edin, yoksa GPU belleği sızar.
- `onBodies`, `WorldScene` için kararlı bir fonksiyon olmalıdır.
- Key'ler hareketli şekiller arasında benzersiz olmalıdır ve oda kodu bunları `world:object("key")` ile bulur.
- Ctrl+S bir alana yazarken de çalışır, ama alanın henüz commit edilmemiş metni önce commit edilmez (blur'da commit eder).
- `onDirty` ve Open düğmesi: kaydedilmemiş değişiklikler varken sürüm değiştiremezsiniz.

## Nasıl değiştirilir

1. **Yeni bir şekil türü eklemek (örneğin koni).** Türü `shapes.ts` içindeki `Kind`'a ekleyin; `toBody` ve `fromBody` içinde ele alın (ve `@/lib/world-file` içindeki `WorldShape`'te ve sunucuda); `presets`'e bir preset ekleyin; `build` içine ve `EditorScene`'in sınır kodu içine bir geometri durumu ekleyin; gizmo işleyicisindeki ölçek pişirmeyi güncelleyin; dosya bunu içerebiliyorsa `world-scene.tsx`'e ekleyin; `world-editor.tsx` içindeki yan kart alanlarını güncelleyin.
2. **Yeni bir preset eklemek (örneğin Stairs).** `shapes.ts` içindeki `presets`'e bir `make(at)` fonksiyonuyla bir girdi ekleyin. Çubuk bunu otomatik gösterir.
3. **Bir sınırı ya da snap'i değiştirmek.** Hareketli şekil sınırı: `shapes.ts` içindeki `maxObjects`. Snap'ler: `EditorScene` içindeki üçüncü effect. Geçmiş derinliği: `world-editor.tsx` içindeki `commit`.
4. **Kısayol tuşu eklemek.** Bir araç için `modes`'a ekleyin ya da `WorldEditor`'ın klavye effect'ine bir dal ekleyin.
5. **Yeni bir hata metni eklemek.** Create: `world-list.tsx` içindeki `problems`. Save: `world-editor.tsx` içindeki `saveErrors`. Delete: `world-viewer.tsx` içindeki `remove` fonksiyonu.
