# frontend-dashboard-game-root — bölüm 1: bir oyunun panel sayfalarının ortak parçaları

## Bu bölüm nedir

Ansekai bir oyun backend'idir (arka uç): oyun geliştiricileri bir web panelinde (dashboard) bir "oyun" oluşturur, sonra ona özellikler açar. Her özellik bir "modül"dür (Player Data, Realtime Database, Storage, Cache, Plugins, Loops, Rooms, Mail ve benzerleri). "Plugin", bir istemci çağırdığında sunucuda çalışan bir Luau betiğidir (script). "Loop", saniyede birçok kez çalışan bir Luau betiğidir (bir "tick"). "Room", oyuncuların katıldığı kısa ömürlü bir maçtır. "Kumi" görsel betik aracıdır: düğümler (node) ve teller çizersiniz, Kumi Luau kodunu sizin yerinize yazar. "Luau", tüm sunucu betiklerinde kullanılan Lua lehçesidir. "Main" ana sunucudur, "node" ise bir bölgedeki oyun sunucusudur; panel, frontend'in Next.js sunucusuyla konuşur ve o sunucunun `/api/...` yolları çağrıları iletir.

Bu bölüm `frontend/src/app/dashboard/games/[gameId]` klasörünün en üst seviyesidir. Tek bir modülün sayfasını içermez (onlar `data`, `realtime`, `plugins`, `loops`, `rooms`, `mail`, `stats`, `settings` gibi alt klasörlerdedir). Hepsinin ortak kullandığı parçaları içerir: sayfa çerçevesi (layout, yan menü, ana sayfa), kullanım ve fatura paneli, etkinlik grafikleri, her modülde bulunan "ayar çarkı" penceresi, veri modüllerinin kullandığı erişim kuralı ve JSON değer düzenleyicileri ve tüm betik düzenleyicisi (Luau tamamlamalı bir metin düzenleyici ile Kumi düğüm düzenleyicisi ve ikisi arasındaki geçiş).

Buradaki her şey Next.js (App Router) içinde bir React bileşenidir. `"use client"` ile işaretli dosyalar tarayıcıda çalışır. Bu işaret olmayanlar (`layout.tsx`, `page.tsx`) sunucuda çalışır. Tarayıcı bileşenleri oyun sunucularıyla asla doğrudan konuşmaz. Aynı sitenin `/api/game/...` veya `/api/games/...` yollarını çağırır ve küçük bir durum gösterir. Yol işleyicilerinin (route handler) kendisi bu parçanın dışındadır.

## Baştan sona nasıl çalışır

```
URL /dashboard/games/<gameId>/...
  layout.tsx
    |- Menu -> GameMenu (side menu, built from lib/modules)
    |- Content
         |- getGame(gameId): is game.locked ?
         |    no  -> children
         |    yes -> notice + KeepOpen + DeleteGame, children inside a disabled <fieldset>
         |- page.tsx (Home) -> UsagePanel (polls /api/game/usage every 2 s)
         |- stats/page.tsx   -> ActivityPanel (polls /api/game/metrics every 60 s)
         |- <module>/page.tsx -> ModuleSettings (gear dialog)
                                    |- ExclusiveSwitch -> POST /api/game/module
                                    |- ModuleLimitsEditor -> POST /api/game/limits
                                    |- extra tab (for example AccessRules)
         |- data / realtime browsers -> ValueEditor -> POST <endpoint>/set | /delete
         |- plugin / loop / room editors -> ScriptArea
                                              |- CodeArea (CodeMirror + completions.ts)
                                              |- KumiArea (React Flow canvas, lib/kumi/*)
```

Bir modül ayarının kaydedilmesi: tıklama ekranı hemen günceller, bir promise zinciri kayıtları birbiri ardına gönderir, bir hata olursa ekran geri alınır ve pencerenin arkasındaki sayfa yalnızca pencere kapanınca yenilenir.

Bir betiğin düzenlenmesi: `ScriptArea` en son kodu ve grafiği bir ref içinde tutar. Kumi açıkken her grafik değişikliği `compile` ile derlenir ve Luau metni yukarı gönderilir. Kullanıcı Kumi'yi kapatınca, Kumi'nin yazdığı Luau düz kod olarak kalır.

## Dosyalar

### `access-rules.tsx` — "varsayılan erişim artı isim başına kurallar" düzenleyicisi

Bir varsayılan erişim seviyesi (radyo düğmeleri), bir kural listesi (her birinde bir isim ve bir erişim seviyesi) ve bir kaydet düğmesi olan bir form. Erişim türü üzerinde geneldir (generic), bu yüzden aynı bileşen iki modüle hizmet eder: Player Data modülü (anahtar başına kurallar) ve Realtime Database modülü (yol başına kurallar). `data/data-settings.tsx` ve `realtime/realtime-settings.tsx` tarafından kullanılır.

#### `type AccessOption<Access>`
Tek bir seçenek: `id` (sunucuya gönderilen değer), `label` (kısa ad) ve `text` (tek satırlık açıklama).

#### `type AccessRulesProps<Access extends string>`
Props'lar. `gameId`; `endpoint` (POST yapılacak API yolu); `field` (`"keys"` veya `"paths"`, istek gövdesindeki kurallar nesnesinin adı); `options` (erişim seçenekleri); `fallback` (kayıtlı varsayılan erişim); `rules` (kayıtlı isim -> erişim eşlemesi); `newRule` (yeni eklenen bir kuralın başladığı erişim); `placeholder` (isim kutusundaki ipucu); `hint`, `title`, `save` (metinler); `onSaved` (başarılı kayıttan sonra çağrılır, böylece üst bileşen pencereyi değişmiş olarak işaretleyebilir).

#### `const maxRules = 200`
Formun eklemeye izin verdiği en fazla kural sayısı. "+ Add rule" düğmesi 200'de kaybolur. (Sunucunun kendi sınırını uygulayıp uygulamadığı burada görünmez.)

#### `function AccessRules(...)`
Formu çizer. State: `fallback` (varsayılan erişim), `rules` (kayıtlı eşlemeden oluşturulan `{name, access}` listesi), `pending` ve `status` (`"saved"`, `"invalid"`, `"failed"` veya null). Başlangıç durumu bir kez okunur; props sonradan değişirse sıfırlanmaz.
- İç `change(index, part)`: tek bir kuralı yamalanmış bir kopyayla değiştirir ve durum mesajını temizler.
- İç `save()`: `endpoint`'e `{ gameId, defaultAccess, [field]: { name: access, ... } }` JSON'unu POST eder. İsimler `trim()` ile kırpılır; liste bir nesneye çevrilir, bu yüzden aynı isimli iki kural tek kurala dönüşür (sonuncusu kazanır). Başarılı yanıtta `status = "saved"` yapar ve `onSaved()` çağırır. HTTP 400 "invalid" gösterir (metin, isimlerin yalnızca harf, rakam ve `_ - . :` kullanabileceğini söyler); diğer her hata veya ağ hatası "failed" gösterir. `pending`, çağrı sırasında düğmeyi devre dışı bırakır.
- Bir kuralı kaldırmak onu listeden süzer; silme düğmesinde `aria-label="Remove rule"` vardır.
Sınır durumları: boş bir isim boş bir anahtar olarak gönderilir ve sunucu büyük olasılıkla 400 döner (belirsiz: sunucu denetimi bu parçanın dışındadır). Düğmeye basılana kadar hiçbir şey kaydedilmez.

### `activity-panel.tsx` — oyuncuların yaptıklarının grafikleri

`stats/page.tsx` tarafından kullanılır. Seçilen bir aralık için beş sayı kutusu ve yedi grafik gösterir, her dakika yenilenir.

#### `const kRanges`
`["24h", "7d", "30d"]`, aralık düğmeleri.

#### `const rangeName`
Bir aralığı başlık metnine eşler ("The last day", "The last week", "The last month").

#### `function ActivityPanel({ gameId })`
State: `range` (varsayılan `"24h"`), `series` (son yanıt) ve `failed`. Bir effect, `/api/game/metrics?id=<gameId>&range=<range>` adresini `cache: "no-store"` ile hemen ve sonra her 60 000 ms'de bir çeker. `active` bayrağı, temizlenmiş bir effect'ten gelen geç yanıtların state'i değiştirmesini engeller. Kötü bir yanıt `failed` yapar ("The graphs couldn't load, they try again in a minute." gösterir); eski veri kalır.
İçerideki yardımcılar: `sum(key)` bir alanı tüm noktalar üzerinden toplar, `peak(key)` en büyük değeri alır, `last` en yeni noktadır. `per`, çözünürlük 3600 sn veya daha fazlaysa "an hour", değilse "a minute" olur (yorum, iki gün için dakikada bir nokta ve üç ay için saatte bir nokta olduğunu söyler).
Kutular: Live players (en yeni `connections`, tepe değer), Calls (`calls` toplamı, hata yüzdesi; hatalar çağrıların yüzde 0,1'inden azsa iki ondalıkla), Rooms (en yeni `rooms` ve `roomPlayers`), Data traffic (`read` + `written` bayt olarak, oda trafiği `roomSent` + `roomReceived`), Plugin runs (`runs`, `lateTicks`). İlk yanıttan önce bir kutuda en dash (kısa çizgi) gösterilir.
Grafikler `@/components/metric-chart` içindeki `MetricChart`'ı kullanır: Calls (calls, errors, refused by limits), Live players, Rooms, Data traffic, Room traffic, Late ticks, Plugin runs. `chart(title, lines, format)` ortak props'ları dolduran küçük bir yardımcıdır (`span`, `series.span`'dan ms olarak, varsayılan 86 400 sn; `resolution` ms olarak, varsayılan 60 sn; dil `"en"`).
Sınır durumları: dil burada İngilizceye sabitlenmiştir. Sıfıra bölme, hata yüzdesi yalnızca `calls > 0` iken gösterildiği için önlenir.

### `code-area.tsx` — Luau için CodeMirror metin düzenleyicisi

CodeMirror 6 bir tarayıcı kod düzenleyici kütüphanesidir. Bu dosya satır numaraları, geçmiş (geri alma), parantez kapatma, Lua renkleri, `completions.ts`'ten otomatik tamamlama ve kaydetmek için Ctrl/Cmd+S olan tek bir düzenleyici kurar. Yalnızca `script-area.tsx` tarafından kullanılır.

#### `type CodeAreaProps`
`start` (yalnızca ilk metin; sonrasında metin düzenleyiciye aittir), `kind` (`"plugin" | "loop" | "room"`, hangi tamamlamaların sunulacağını belirler), `onChange(text)` ve `onSave()`.

#### `const theme`
`EditorView.theme` ile kurulmuş koyu bir düzenleyici teması: saydam arka plan, açık renkli metin, monospace yazı tipi, seçim, parantez eşleşmesi, otomatik tamamlama açılır penceresi ve snippet alanı renkleri. Koda gömülü renkler, koyu düzenleyici kutusuna uyan mor/gri tonlardır.

#### `const colors`
Lua token'ları için bir `HighlightStyle`: yorumlar gri italik, anahtar sözcükler mor, dizgiler (string) yeşil, sayılar/boolean'lar/nil turuncu, fonksiyon adları mavi, operatörler açık gri.

#### `function CodeArea(...)`
Boş bir `div` çizer (`styles.ideCode`, yumuşak kaydırma kütüphanesi tekerleği çalmasın diye `data-lenis-prevent`) ve düzenleyiciyi bir effect içinde kurar. `handlers`, her zaman en yeni `onChange`/`onSave`'i gösteren bir ref'tir, böylece üst bileşen yeniden çizildiğinde düzenleyicinin yeniden kurulması gerekmez. Düzenleyici yalnızca `start` veya `kind` değişince yeniden kurulur; temizlik `view.destroy()` çağırır. Eklentiler (extensions): satır numaraları, geçmiş, çizilmiş seçim, girişte girinti, parantez eşleştirme, parantez kapatma, `autocompletion({ override: [luauCompletions(kind)], icons: false, defaultKeymap: false })`, iki boşluklu girinti birimi, etkin satır, `StreamLanguage.define(lua)` (Luau renklendirme için Lua'ya yeterince yakındır), sekme boyutu 2. Tuş haritası sırası: Mod-s (`onSave` çağırır ve true döner, böylece tarayıcı sayfayı kaydetmez), tamamlama tuşları, parantez kapatma tuşları, Tab bir tamamlamayı kabul eder, varsayılan tuşlar, geçmiş tuşları, `indentWithTab`. Bir güncelleme dinleyicisi `onChange(doc text)` işlevini yalnızca belge değiştiğinde çağırır.
Tuzak: `start` bir bağımlılık olduğundan, bir üst bileşen her tuş vuruşunda yeni bir `start` verirse düzenleyici yeniden kurulur ve odağı kaybeder. `ScriptArea`, yalnızca mod geçişinde değişen `mode.code` değerini verir, bu yüzden güvenlidir.

### `completions.ts` — yazarken düzenleyicinin önerdikleri

Düz bir modül (React yok). Sunucunun Luau sandbox'ında (korumalı ortam) gerçekten var olan her şeyi elle listeler, böylece düzenleyici asla başarısız olacak bir şey önermez. Başlık yorumu der ki: yalnızca sandbox'ta gerçekten var olanlar listelenir. Sandbox'a bir fonksiyon eklenirse buraya da eklenmelidir (belirsiz: bu dosya ile sandbox arasında otomatik bir denetim yoktur).

#### `function call(label, template, detail, info)`
Fonksiyon türünde bir snippet tamamlaması üretir. `template`, `${player}` gibi CodeMirror snippet alanlarını kullanır; `detail` kısa imzadır; `info` yardım metnidir.

#### Üye listeleri (`const ...Members`)
Her biri, noktadan sonra gösterilen bir tamamlama listesidir:
- `dataMembers` (`ansekai.data`): get, list, set (isteğe bağlı sürüm; sürüm 0 yalnızca oluşturur), delete, increment.
- `realtimeMembers` (`ansekai.realtime`): get, list, set, delete (yollar, tüm oyun tarafından paylaşılır).
- `storageMembers` (`ansekai.storage`): info, list, read (en fazla 1 MB), url (imzalı bağlantı, varsayılan bir saat, en fazla bir hafta), setAccess, delete.
- `cacheMembers` (`ansekai.cache`): get, set (seçenekler player, tier memory veya disk, ttl, onlyIfAbsent), delete, increment.
- `physicsMembers` (`ansekai.physics`): Jolt Physics (3D) için `world`; world ve body yöntemlerini sayan uzun yardım metniyle, `maxBodies` varsayılanı 1024, en fazla 4096.
- `physics2dMembers` (`ansekai.physics2d`): Box2D (2D) için `world`.
- `roomsMembers` (`ansekai.rooms`): create, add, close, list.
- `mailMembers` (`ansekai.mail`): send (bir oyuncu ve seçenekler: template, params, language, from ve key; true ya da false ve nedeni).
- `roomMembers` (`ansekai.room`): id, data, players, send, broadcast, kick, close ve bir ad alanı (namespace) olarak `sync`.
- `syncMembers` (`ansekai.room.sync`): position, objects (senkronize nesneler; "sync" fizik/nesne eşitleme özelliğidir).
- `pluginMembers`: rpc, on, every (bir zamanlayıcı, en fazla 60 saniye).
- `sharedMembers`: fail, log ve data, realtime, storage, cache, physics, physics2d, rooms, mail ad alanları.
- `loopMembers`: tick, start, stop.
- `roomEvents`: `on` (join, leave veya üçüncü bir argümanlı message) ve `room`.
- `pluginContext`, `loopContext`, `roomContext`: `ctx` argümanının alanları (player, plugin; tick, rate, loop; tick, rate, room).
- `eventMembers`: `event.player`.

#### `export const libraries`
Bir Lua kütüphane adından (string, table, math, os, bit32, coroutine, utf8) sandbox'ta bulunan fonksiyon adlarına eşleme. Dışa aktarılır (bugün dosya dışında hiçbir şey içe aktarmıyor, grep başka kullanıcı bulmadı).

#### `export const globals`
Sunulan global fonksiyonlar (assert, error, pairs, pcall, print, tostring, typeof ve benzerleri). Bu da dışa aktarılır, yine yalnızca burada kullanılır.

#### `const keywords`
`continue` dahil Luau anahtar sözcükleri.

#### `const hooks`
Plugin'lerde `ansekai.on("...")` için üç hook adı: `player.registered`, `player.signed_in` ve `player.verified` (oyuncu e-postasını bir kodla kanıtladıktan sonra).

#### `const codeBlocks`, `pluginBlocks`, `loopBlocks`, `roomBlocks`
Tüm bir bloğu yazmak için snippet şablonları: if, for, function, local function (ortak); rpc, hook, job (plugin'ler); tick, start, stop (loop'lar); join, message, leave artı loop blokları (room'lar).

#### `function topLevel(blocks)`
Düz bir sözcük yazınca sunulan listeyi kurar: bloklar, kod blokları, `ansekai` sözcüğü (10 puan öne alınır), kütüphane adları, globaller ve zaten bir blok etiketi olmayan anahtar sözcükler.

#### `const shared`
Noktalı bir önekten (örneğin `"ansekai.data"` veya `"string"`) onun ardından sunulacak üyelere eşleme. `libraries` içindeki her kütüphaneyi içerir.

#### `const kinds`
Her tür için (`plugin`, `loop`, `room`): `top` (üst seviye liste) ve `members` (ortak eşleme artı o türün eklediği şeyler: `ansekai`, `ctx`, `event`, `ansekai.room`, `ansekai.room.sync`). Plugin, loop ve room'un birbirinden ayrıldığı yer burasıdır.

#### `function namesIn(text, skip)`
Dosyanın imleçten önce kendisinin tanımladığı isimleri bulur (`skip` imleç ofsetidir): `local x`, `local function f`, `function f`, `for k, v` ve fonksiyon parametreleri. Gerçek bir ayrıştırıcı (parser) değil, bir regex taramasıdır; bu yüzden kapsam dışı bir ismi önerebilir veya sıra dışı biçimleri kaçırabilir. İsimler 5 puan öne alınır ve değişken olarak türlenir.

#### `function luauCompletions(kind)`
CodeMirror'ın her tuş vuruşunda çağırdığı tamamlama fonksiyonunu döndürür. Karar sırası: (1) bir yorumun içinde tamamlama yok; (2) bu satırda imleçten önceki metin `ansekai.on("<partial>` ile eşleşirse hook adlarını sun, ama room'larda değil (room'lar join/leave/message kullanır); (3) diğer her dizgenin içinde hiçbir şey yok; (4) imleçten önceki sözcüğü "bir harf veya `_`, sonra harfler, rakamlar, noktalar ve isteğe bağlı son bir nokta" deseniyle al; böyle bir sözcük yoksa (örneğin boş bir yerde) Ctrl+Space ile bile hiçbir şey döndürmez; (5) nokta varsa, son noktadan önceki her şeyi `members` içinde ara ve onları sun, bilinmiyorsa hiçbir şey sunma; (6) kodda "boş sözcük ve açıkça istenmedi" denetimi vardır, ancak desen en az bir karakter gerektirdiğinden asla doğru olamaz (ölü kod, dead code); (7) aksi halde yerel isimleri artı üst seviye listeyi sun. `code-area.tsx` tarafından kullanılır.
Sınır durumu: yalnızca eşlemede birebir bulunan noktalı zincirler çalışır. Bir world tutan değişken (`local w = ansekai.physics.world()`) üye tamamlaması almaz.

### `delete-game.tsx` — "Delete this game" kutusu

#### `const errors`
`name_mismatch` ve `game_not_found` sunucu hata kodlarını mesajlara eşler.

#### `function DeleteGame({ gameId, name })`
Bir "tehlike bölgesi" (danger zone) bölümü ve bir `<dialog>`. "Delete game" düğmesine basmak yazılan metni ve hatayı temizler, sonra pencereyi `showModal` ile açar. Kullanıcı oyunun adını tam olarak yazmalıdır; gönder düğmesi `typed === name` olana kadar devre dışı kalır. Göndermek `{ gameId, name: typed }` verisini `/api/game/delete` adresine POST eder. Başarıda `/dashboard` adresine gider (`router.push`) ve yeniler. Başarısızlıkta eşlenen mesajı veya "Couldn't delete the game. Try again." gösterir; ağ hatası "Can't reach the server. Check your connection." gösterir.
Görünen metin etkisini söyler: oyuncular giriş yapamaz, loop'lar hemen durur, oyuncular, kayıtlar ve dosyalar 60 gün sonra silinir ve kullanım faturada kalır. Bu 60 gün bu dosyadaki bir metindir; gerçek gecikme sunucudadır (belirsiz: burada denetlenmedi).
`layout.tsx` (yalnızca oyun kilitliyken) ve `settings/page.tsx` tarafından çağrılır.

### `exclusive-switch.tsx` — bir modül için "Only this connection" kilidi

Her modül bir bağlantı modu seçer (http, websocket, webtransport, tcp, udp). "Only this connection" açıksa, diğer tüm bağlantı türleri reddedilir. Bunu hemen açmak, çevrimiçi her oyuncunun bir sonraki çağrısını bozardı, bu yüzden anahtar beklemeye de alınabilir (1 ila 30 gün).

#### `type ExclusiveSwitchProps`
`gameId`, `module`, `config` (bir `ModuleConfig`), `webSdk` (Web SDK, HTTP'yi açık tutar), `onSaved(change)`.

#### `const units`
Saat (3600 sn) ve gün (86 400 sn).

#### `const maxSeconds`
Saniye cinsinden 30 gün, en uzun bekleme.

#### `function fullDate(date)`
Bir ISO tarihini en-US'de "orta tarih, kısa saat" olarak biçimlendirir.

#### `function ExclusiveSwitch(...)`
State: `choosing` (seçici açık), `amount` (varsayılan 1), `unit` (varsayılan saat), `pending`, `failed`. Türetilenler: `name` (geçerli modun etiketi), `waiting` (henüz exclusive değil, ama `exclusiveFrom` ayarlı, yani bir başlangıç planlanmış), `seconds` ve `tooLong` (0 < seconds <= 30 gün değilse true).
- İç `send(on, delay = 0)`: `/api/game/module` adresine tüm modül yapılandırmasını (gameId, module, mode, delivery, encryption, keyExchange, sdkAccess) artı açarken `exclusive: on` ve `exclusiveIn: delay` POST eder. Başarıda `onSaved`'i `exclusive: on && delay === 0` ve `exclusiveFrom` ile (şimdi + delay ISO tarihi olarak, kapatırken null) çağırır, sonra seçiciyi kapatır. Başarısızlıkta `failed` ayarlanır.
- Açıklama metni duruma göre değişir. Kapalı: başka yoldan gelen bir istemci yine yanıt alır ve taşınması söylenir. Açık: yalnızca mod yanıt verir; mod HTTP değilse ve Web SDK açıksa HTTP de açık kalır; TCP/UDP için tarayıcı modları açık kalır; `storage` modülü için HTTP, imzalı bağlantılar için açık kalır ve dosya baytları Files sekmesinin yolunu izler. Bekleniyor: başlangıç tarihini gösterir.
- Anahtar düğmesi: kilit açıksa veya bekliyorsa, tıklama onu kapatır (`send(false)`); aksi halde seçiciyi aç/kapat yapar. "Turn on now" gecikme 0 gönderir; "Turn on later" seçilen saniyeleri gönderir.
- Bir başlangıç beklerken (ve seçici kapalıyken) ikinci bir "Turn on now" düğmesi gösterilir, böylece bekleme atlanabilir. Seçici açıksa ve `tooLong` true ise "Wait 30 days at most." metni gösterilir. Bekleme metni, `fullDate` yanında `timeAgo` kullanır (içe aktarılan yardımcı, bu parçanın dışında).
- Sabit bir not, yedeğin (fallback) olmadığını, çevrimiçi oyuncunun bir çağrıda başarısız olduğunu ve Ansekai SDK'larının kendiliğinden yeniden denediğini, özel bir istemcinin ise protokolü yanıttan okuması gerektiğini açıklar.
Sınır durumu: kutu temizlenirse `amount` NaN olabilir (`valueAsNumber`); o zaman `seconds` NaN olur ve `tooLong` true olur, böylece düğme devre dışı kalır. `module-settings.tsx` tarafından kullanılır.

### `game-menu.tsx` — bir oyunun yan menüsü

#### `function GameMenu({ gameId })`
`SideMenu`'yu "All games" geri bağlantısı ve gruplarla çizer: Home (tam eşleşme) ve SDK; `moduleGroups`'un her girdisi için bir grup, o grubun `gameModules`'ünü listeler (yol, ikon = modül id'si, etiket); ve Stats ile Settings içeren son bir grup. Menüye bir modül eklemek için onu burada değil `lib/modules` içinde ekleyin.

### `keep-open.tsx` — açık kalacak oyunu seçme

#### `function KeepOpen({ gameId, label, failed })`
`/api/games/keep` adresine `{ gameId }` POST eden bir düğme. Bir plan, hesabın sahip olduğundan az oyuna izin verdiğinde, fazla oyunlar "kilitli" olur. Sahip açık kalacak birini seçer ve hesabın başka bir oyunu onun yerine durdurulur. Başarıda `router.refresh()` çağırır; başarısızlıkta `failed` metnini `role="alert"` ile gösterir. `label` ve `failed` sözlükten çevrilmiş gelir. `layout.tsx` tarafından kullanılır.

### `kumi-area.tsx` — Kumi görsel düğüm düzenleyicisi

Kumi çizilmiş bir grafiği Luau'ya çevirir. Bu dosya, React Flow (`@xyflow/react`) üzerindeki düzenleyici arayüzüdür. Grafik veri türleri, düğüm tanımları, derleyici, içe aktarıcı ve yerleşim `@/lib/kumi/*` içindedir (bu parçanın dışında). `script-area.tsx` tarafından kullanılır.

#### `type KumiAreaProps`
`start` (yalnızca ilk grafik), `kind`, `error` (sunucudan bir Luau hata metni; satır numarası bir düğümü gösterir), `onChange(graph, compiled)`, `onSave`.

#### `type NodeData`, `type KumiNode`
Bir tuval düğümünün verisi: `{ type, values }`; `KumiNode`, `"kumi"` türünde bir React Flow düğümüdür.

#### `type Shared` ve `SharedContext`
Her düğüm görünümünün ihtiyaç duyduğu şeyler: `variables`, `connected` (bir telin ulaştığı girişler için `node:pin` kümesi), `linked` (teli olan her pin, dolu çizilir), `problems` (düğüm id'si başına mesajlar), `broken` (son sunucu hatasının düğümü), `setValue` ve `mail` (null ya da oyunun şablonları ve bağlı adresleri). Bir düğümü sürüklemek diğerlerini yeniden kurmasın diye context ile verilir.

#### `type Mail`
`{ addresses, templates }`: bağlı adresler ve her şablon için adı, virgülle birleştirilmiş parametre adları ve dilleri. Send mail düğümleri içindir. `Listed` türü ve `languageName` `mail/templates`'ten, `Account` türü `settings/mail-accounts`'tan gelir.

#### `export const categoryColors`
Düğüm kategorisi başına renk (Events, Flow, Variables, Values, Math, Logic, Text, Tables, Physics, Physics 2D, Player Data, Realtime, Files, Cache, Rooms, Mail, This room, Server). Dışa aktarılır, ama başka hiçbir dosya kullanmaz (grep).

#### `const pinColors`
Pin türü başına renk: exec, any, number, string, boolean, table, vector, world, body, world2d, body2d.

#### `const categories`, `const variableTypes`, `const starters`, `let counter`, `newId(prefix)`
`categories`, `nodeDefs`'ten gelen benzersiz düğüm kategorileri listesidir. `variableTypes` izin verilen değişken türleridir. `starters` her türün ilk düğümünü adlandırır (`rpc`, `tick`, `room.join`), `script-area.tsx` içindeki tabloyla aynıdır. `newId`, bir oturum içinde benzersiz olan `n<time36><counter36>` gibi id'ler üretir.

#### `function toFlow(graph)` ve `function fromFlow(nodes, edges, variables)`
Kayıtlı `Graph` (x, y, values'lu düğümler; from/out/to/in'li kenarlar; sürüm 1) ile React Flow düğümleri/kenarları arasında dönüştürür. `fromFlow` konumları tam sayıya yuvarlar ve eksik bir tutamaç (handle) için `""` kullanır.

#### `function outputType(nodes, id, pin)` ve `function inputType(...)`
Bir düğümün çıkış veya giriş pininin türünü `pinsOf`'a sorarak bulur (bazı düğümler alanlarına göre pin değiştirdiği için pinleri düğümün değerlerinden hesaplar). Düğüm veya pin yoksa null döner.

#### `function styled(edge, nodes, known?)`
Bir kenara görünümünü verir: taşıdığı türün rengi; exec telleri için daha kalın (2,6) ve biraz daha opak.

#### `function pinLook(type, linked)`
Sınıfı (exec için kapsül, veri için halka; bağlıysa dolu) ve `--pin` CSS değişkenini döndürür.

#### `function LanguageInput({ node, template, value })`
Bir Send mail düğümünün Language girişi, ona bir tel ulaşmadığı sürece: seçili şablonun dillerini ve en başta "The first one"ı (değer yok) taşıyan bir açılır liste. Düğümde yazan ama şablonda artık olmayan bir dil listede kalır.

#### `function FieldInput({ node, field, value })`
Bir düğümün başlık alanındaki tek bir alanı çizer: boolean için onay kutusu, select için açılır liste (`variable` adlı alan grafiğin değişkenlerini, `hook` adlı alan hook'ları, aksi halde `field.options` listeler) veya metin/sayı girişi. Boş bir sayı kutusu null olur.
Send mail'in `template` ve `from` alanları `shared.mail` üzerinde birer açılır listedir: şablon adları ve en başta "The one for codes" (boş değer) olmak üzere bağlı adresler. Düğümde yazan ama oyunda artık olmayan bir ad listede kalır, böylece okunabilir. Bir şablon seçmek gizli `params` alanına onun parametrelerini de yazar ve düğüm onların girişlerini alır.

#### `function InlineValue({ node, pin, value })`
Teli olmayan bir giriş pini için: boolean için onay kutusu, number, string veya any için bir giriş; diğer türler için (table, vector...) hiçbir şey.

#### `const KumiNodeView`
Düğüm bileşeni (memoized). Türün tanımı yoksa "Unknown node" gösterir. Bir `symbol`'ü olan düğüm (+ gibi operatörler) kompakt çizilir: girişler, sembol, bir çıkış. Diğer düğümler bir başlık (nokta, başlık; get/set variable düğümleri değişken adını gösterir), alanlar (get/set variable için yalnızca `variable` alanı, `hidden` olan bir alan asla), solda girişler, sağda çıkışlar ve alt bilgi olarak ilk sorunu gösterir. Send mail düğümü, Language girişinde `LanguageInput`'u gösterir. Şablonu Mail sayfasında artık yoksa ya da adresi artık bağlı değilse bunu da alt bilgide söyler; şablonunun parametreleri değiştiyse onları alan bir düğme gösterir. Sorunu olan veya sunucu hatası olan bir düğüm hatalı stille çizilir. Saf (pure) düğümler ekstra bir sınıf alır.

#### `const nodeTypes`
React Flow için `{ kumi: KumiNodeView }`.

#### `function Palette({ kind, onAdd })`
Düğümlerin sol listesi: bir arama kutusu ve kategoriler. Yalnızca `kinds` listesi bu türü içeren ve başlığı, kategorisi veya info'su aramayı içeren tanımları gösterir. Bir tıklama düğümü ortaya ekler; sürüklemek, `Canvas.drop` için `application/kumi` verisini ayarlar.

#### `type Dropped` ve `function matchingPin(def, side, type)`
`Dropped`, bir telin boş tuvalde bırakıldığı yeri hatırlar (menü konumu, akış konumu, geldiği düğüm ve pin, taraf, tür). `matchingPin`, aday bir düğümün hangi pininin o teli alabileceğini bulur (`fits` kullanarak) ve tam aynı türdeki pini tercih eder.

#### `function DropMenu({ dropped, kind, onChoose, onClose })`
Boşta kalan bir tele uyan düğümlerin açılır penceresi (olaylar hariç). Bir arama kutusu, seçmek için ok tuşları ve Enter, kapatmak için Escape, etkin öğe için görünüme kaydırma ve dışarı tıklamada kapatan bir yakalama evresi (capture-phase) `pointerdown` dinleyicisi vardır.

#### `function Variables({ variables, onChange })`
Grafiğin değişkenler paneli: isim, tür, başlangıç değeri (boolean için onay kutusu; number, string ve any dışındaki türler için devre dışı bir kutu), kaldır ve "Add a variable" (ad `valueN`, tür number, başlangıç 0). Bir türü değiştirmek başlangıç değerini sıfırlar (boolean için false, aksi halde null).

#### `function Canvas(props)`
Ana düzenleyici. State: nodes, edges, variables, `showCode`, `dropped`. `first`, `start`'tan bir kez hesaplanır. `graph` (state'ten) ve `compiled` (`compile(graph, kind)`) memoize edilir. Bir effect, `onChange(graph, compiled)` işlevini yalnızca grafiğin JSON'u bir öncekinden farklıysa gönderir (böylece açmak değişiklik sayılmaz). `broken`, `nodeOfError` ile bulunur.
- `setValue`: bir düğümün tek bir değerini günceller.
- `mail`: grafikte bir `mail.send` düğümü olduğunda bir effect `GET /api/game/mail` ve `GET /api/game/mail/templates` ister (oyun kimliği `useParams`'tan gelir), adresleri, şablonları ve onların parametreleriyle dillerini tutar. Böyle bir düğümü olmayan grafik hiçbir şey istemez. Cevap gelmezse düğümler ellerindekini korur.
- `shared`: context'i kurar (düğüm başına sorunlar, connected/linked pin kümeleri).
- `add(def, at?)`: tuval merkezine veya verilen bir noktaya düğüm ekler; get/set variable düğümleri ilk değişkeni alır; yeni düğüm seçilir.
- `connect(connection, known?)`: bir tel ekler; bir giriş yalnızca bir tel kabul eder ve bir exec çıkışı tek bir düğüme gider, bu yüzden aynı pindeki eski teller kaldırılır.
- `valid`: bir tele yalnızca farklı düğümler arasında ve `fits(from, to)` iken izin verilir.
- `connectEnd`: bir tel boş tuvale bırakıldığında, `DropMenu`'yu ucun yakınında, tuvalin içinde kalacak şekilde açar.
- `chooseDropped`: seçilen düğümü ekler (çıkış teli için sağa, giriş teli için 250 px sola) ve bağlar.
- `arrange` ("Tidy"): ölçülen düğüm boyutlarıyla (yedek 230'a 120) `tidy` çalıştırır ve görünümü sığdırır. 2 düğümün altında devre dışıdır.
- `drop`, `keys` (Ctrl/Cmd+S kaydeder), `focus(node)` (bir sorunun düğümünü ortalar ve seçer).
- `problems`: derleme sorunları artı, zaten aralarında değilse sunucu hatası.
Yan panelde Variables, Problems (düğüme odaklanmak için tıkla) ve `compiled.source`'un Show/Hide Luau önizlemesi vardır. Boş bir tuval, başlangıç olayını eklemek için bir düğme gösterir.
React Flow elemanındaki ayarlar: açık renk modu, Backspace veya Delete ile silme, en düşük yakınlaştırma 0,2, fitView en fazla 1x, atıf (attribution) gizli.

#### `function KumiArea(props)`
`Canvas`'ı `ReactFlowProvider` içine sarar (`useReactFlow` için gerekli). Dışa aktarılan giriş noktasıdır.

### `layout.tsx` — bir oyunun altındaki her sayfanın çerçevesi

#### `function GameLayout({ children, params })`
Sunucu bileşeni. Kabuğu çizer: bir menü (boş bir `aside` yedeğiyle `Suspense` içinde) ve bir içerik alanı (yedeksiz `Suspense` içinde). Bu Next.js sürümünde `params` bir promise olduğu için Suspense gereklidir.

#### `async function Menu({ params })`
`params`'ı bekler (await) ve `GameMenu`'yu çizer.

#### `async function Content({ params, children })`
Site ayarlarını (`getSite`) ve oyunu (`getGame`) paralel yükler. Oyun kilitli değilse (veya yoksa) children'ı olduğu gibi döndürür. Kilitliyse (planın oyun sınırını aşmışsa), üstte bir bildirim (metin `gameLocked`, bir `KeepOpen` düğmesi ve `DeleteGame` kutusu) gösterir ve children'ı bir `<fieldset disabled>` içine koyar, böylece sayfalardaki her düğme ve alan kapalı olur. Bildirim fieldset'in dışındadır, bu yüzden düğmesi çalışmaya devam eder. Metinler `dictionaries[site.language].dashboard`'dan gelir.

### `module-limits.tsx` — hız sınırı ve IP erişim listeleri

#### `type ModuleLimitsEditorProps`
`gameId`, `module`, `limits` (`ModuleLimits`: `rules`, `allow`, `block`), `view` (`"rate"`, `"access"` veya null; hangi panelin görünür olduğu), `onSaved`.

#### `const maxRules = 10` ve `const defaultRule`
En fazla 10 hız kuralı. Yeni bir kural `{ scope: "ip", windowSeconds: 60, maxRequests: 100, blockSeconds: 300 }` olur.

#### `function toLines(networks)` ve `function fromLines(text)`
Adresleri textarea için satır sonlarıyla birleştirir; satır sonlarından veya virgüllerden böler, kırpar ve boşları atar.

#### `function ModuleLimitsEditor(...)`
İki sekme de bağlı kalır (`hidden` özniteliğiyle gizlenir) ve tek bir Save düğmesini paylaşır, bu yüzden sekme değiştirmek yazılan girdiyi asla kaybettirmez. Hız paneli kuralları düzenler: kimin sayıldığı ("Same IP" veya "All IPs together"), istek sayısı, pencere saniyesi, engel saniyesi (0, sayı düşene kadar yalnızca reddet demektir). Erişim panelinde iki textarea vardır: "Only these can connect" (allow) ve "Never these" (block), satır başına bir adres veya aralık (`10.0.0.0/8` gibi). Kaydet, `/api/game/limits` adresine `{ gameId, module, limits: { rules, allow, block } }` POST eder; 400 "Check the numbers and the addresses." gösterir.
Tuzak: başlangıç state'i `limits`'ten bir kez okunur. `defaultRule` paylaşılan tek bir nesnedir; düzenlemede `change` ile kopyalanır, bu güvenlidir çünkü düzenlemeler yeni nesneler kurar. Temizlenmiş bir sayı kutusu NaN verir, JSON bunu null yapar (sunucu muhtemelen 400 döner; belirsiz).

### `module-settings.tsx` — bir modülün çark düğmesi ve ayar penceresi

#### `type ModuleSettingsProps`
`gameId`, `module`, `config`, `webSdk`, isteğe bağlı `extra` (`{ label, panel(onSaved) }`, yalnızca bu modüle ait bir sekme).

#### `const tabs` ve `type Tab`
Sekmeler: Connection, Security, Rate limit, Access; artı `"extra"`.

#### `function ModuleSettings(...)`
Bir çark düğmesi ve bir `<dialog>` çizer. `gameModules`'ten bilgi: izin verilen `deliveries`, `streams` (stream modülleri TCP ve UDP'yi gizler), `httpOnly` (modül her zaman HTTPS üzerinden bir etag önbelleğiyle yanıt verir, bu yüzden bağlantı seçimi gösterilmez). Türetilenler: `overTls` (http, websocket, webtransport) ve `overLink` (tcp, udp). `browser` varsayılan olarak hem `webtransport` hem `websocket`'tir.
- `toggleBrowser(mode)`: TCP/UDP modülleri için hangi tarayıcı yedeklerinin açık kalacağı; en az biri açık kalmalıdır (son açık olanı kapatacak bir tıklama yok sayılır ve kutusu devre dışıdır).
- `save(change)`: ekranı hemen günceller, sonra `/api/game/module` adresine (mode, delivery, encryption, keyExchange, sdkAccess, browser) bir POST'u, `saving` promise ref'ini kullanarak öncekinin arkasına zincirler, böylece son tıklama kazanır. Başarısızlıkta `saved.current`'a geri alır ve "Couldn't save that. Try again." gösterir. Başarıda `changed` ayarlar.
- `closed()`: pencere kapanınca, bir şey değişmişse `router.refresh()` çağırır, böylece arkadaki sayfa ancak o zaman yetişir.
- `clickBackdrop`: hedefi pencerenin kendisi olan (arka plan) bir tıklama onu kapatır.
Connection sekmesi: SDK access anahtarı, mod seçenekleri, `ExclusiveSwitch`, Browsers seçenekleri (yalnızca TCP/UDP için açık) ve Delivery (yalnızca UDP için açık; kullanılamayanlar devre dışıdır). Security sekmesi: TLS modları için nasıl korunduğunu anlatan bir metin (WebTransport, HTTPS portunun sertifikasıyla QUIC TLS kullanır; HTTP/WebSocket, istemci destekliyorsa kuantuma dayanıklı (quantum safe) bir anahtarla HTTPS portunda TLS kullanır); TCP/UDP için Encryption ve Key exchange seçenekleri ("New sessions use these settings"). Açılır (reveal) bölümler her zaman çizilir ve CSS sınıflarıyla açılır. Rate limit ve Access sekmeleri `ModuleLimitsEditor`'dan gelir. auth, cache, content, data, realtime, storage ve plugins ayarlarında kullanılır.
Tuzak: `ModuleLimitsEditor`, `selected`'ı değil `config.limits`'i (prop) okur, bu yüzden limitler diğer kayıtlarla sıfırlanmaz. `ExclusiveSwitch` sonuçları hem `selected` hem `saved.current` içine birleştirilir.

### `page.tsx` — bir oyunun ana sayfası

#### `export const metadata`
Başlık "Game · Ansekai".

#### `async function Home({ params })`
Oyunu ve kullanıcıyı yükler; oyun yoksa `/dashboard`'a yönlendirir. Adı, bölgeyi ve planın adıyla (`ownPlan(user).name`) `UsagePanel`'i gösterir.

#### `export default function GameHomePage`
`Home`'u `Suspense` içine sarar (params bir promise'tir).

### `script-area.tsx` — bir betiğin etrafındaki Code / Kumi anahtarı

#### `type ScriptAreaProps`
`start` (ilk kod), `graph` (null değilse kodu Kumi yazar), `kind`, `error`, `onChange(source, graph)`, `onSave`.

#### `const starters` ve `const leaveMs`
Tür başına ilk olay düğümü (`rpc`, `tick`, `room.join`) ve solma efekti için 180 ms.

#### `function firstGraph(kind)`
Başlangıç türünde, 0,0 konumunda, varsayılan değerlerle `start` adlı tek bir düğümü olan bir grafik. `nodeDef.get(...)` üzerinde null olmayan bir iddia (non-null assertion) kullanır, bu yüzden başlangıç adları `lib/kumi/nodes` içinde var olmalıdır.

#### `function ScriptArea(...)`
State: `mode` (`{graph, code}`), `asking` (`"empty"`, `"code"` veya null; hangi onay penceresi), `refused` (Kumi'nin neden çizemediği), `leaving`. Ref'ler: `latest` (en yeni kod ve grafik, böylece bir geçiş az önce yazılanı kullanır) ve `timer`.
- `changed(code, next)`: `latest` içine kaydeder ve üst bileşene bildirir.
- `swap(next)`: eski görünümü 180 ms boyunca soldurur (kullanıcı azaltılmış hareket (reduced motion) tercih ediyorsa anında), sonra modu ayarlar ve `changed`'i derlenmiş kaynakla (grafikse) veya kodla çağırır.
- `toKumi()`: boş kod yeni bir grafik başlatır; aksi halde `importCode(code, kind)` onu çizmeyi dener; başarısızlıkta hatayı saklar ve boş bir grafik başlatma seçeneğiyle "Kumi can't draw this code" diye sorar (kaydedince düzenleyici kodu değiştirilir).
- `startEmpty()`, `toCode()`: toCode, Kumi'nin yazdığı Luau'yu tutar ve grafiği bırakır (bir onaydan sonra).
Kayan bir hap (pill) olan bir sekme çifti (Code, Kumi) çizer, sonra geçişte React'in yeniden kurması için bir `key` ile `KumiArea` veya `CodeArea`, ardından iki `ConfirmDialog`. Plugin, loop ve room düzenleyicileri tarafından kullanılır.
Tuzak: zamanlayıcı unmount'ta temizlenir, ama `swap` hızlıca iki kez çağrılırsa ilk zamanlayıcıyı temizler, bu yüzden yalnızca son swap uygulanır.

### `usage-panel.tsx` — bir oyunun ana sayfası: şimdi, fatura, bulut kayıtları

#### `type Usage`
`/api/game/usage` yanıtı: `storage` (tür başına bayt: playerData, realtime, content, files, cache, accountUsed, accountLimit, plan), `live` (loops, loopMemory, cacheMemory, cacheMemoryLimit, ticksPerSecond, cpuPercent (100 bir çekirdektir), budgetPercent), `bill` (planDollars, gameDollars, spentDollars, estimatedDollars, trafik/plugin/loop/indirme/mail için bir `estimate`, monthEnd), `prices`, `realtime`, `plugins`, `loops`.

#### `const refreshMs = 2000`, `const warnAt = 80`
Yenileme aralığı ve "Almost full" gösterilen yüzde.

#### `function dollars(value)`, `percent(value)`, `monthName(month)`, `dayName(day)`, `count(value)`
Biçimlendiriciler: 0 için `$0.00`, çok küçük değerler için "< $0.01"; çok küçükler için "< 0.1%", 10'un altında bir ondalık, aksi halde tabana yuvarlanmış tam sayı (böylece boşluğu olan bir plan asla %100 okunmaz); en-US UTC'de ay ve gün adları; binlik ayraçlar.

#### `function UsagePanel({ gameId, plan })`
`/api/game/usage?id=` adresini hemen ve sonra her 2 saniyede bir `AbortController` ile çeker; abort hataları yok sayılır; başarısızlıklar `failed` ayarlar. İlk yanıta kadar hiçbir şey çizmez (veya bir hata metni çizer). Sonra:
- "Now" istatistikleri: bir çubuklu CPU now (çubuk, 100 ile sınırlı loop bütçe yüzdesidir), Memory now (loop'lar artı cache), Tick rate now.
- Fatura kartı (`unlimited` planda gizli): geçerli plan, şimdiye kadar harcanan, ay sonuna kadar tahmin, parçalar (Realtime traffic, Plugins, Loops, File downloads, Mails) ve fiyatların açıklaması. "Billing isn't connected yet" der.
- Cloud saves kartı: Player Data, Realtime Database, Content, Files, Cache on disk ve Other games (hesabın geri kalanı) için yığılmış (stacked) bir ölçer, "Left" ile birlikte. Yüzde 80'de uyarı ve 100'de "Full, new saves are refused". Üstünde bir cümle, bütün sunuculardaki bütün oyunların birlikte planı ne kadar aştığını, hiçbir şeyin silinmediğini ve daha fazla yer kaplayan bir şeyin kaydedilmediğini söyler. Sınırsız planda ölçek kullanılan miktardır ve "No limit" der.
Sınır durumları: `accountLimit` sıfırsa `full` sonsuz olurdu; `plan` gösterilecek addır, yoksa yerinde `storage.plan` içindeki id durur. `page.tsx` tarafından kullanılır.

### `value-editor.tsx` — tek bir JSON değerini oluşturmak, düzenlemek veya silmek için modal

`data/data-browser.tsx` ve `realtime/realtime-browser.tsx` tarafından kullanılır.

#### `type Editing`
Ya mevcut bir girdi `{ name, value, version }` ya da `{ start }` (yalnızca start yeni bir girdi demektir, `start` isim kutusunun ilk metnidir).

#### `type ValueEditorProps`
`endpoint` (taban yol), `target` (her gövdeye birleştirilen, değerin kime ait olduğunu söyleyen bir nesne), `field` (`"key"` veya `"path"`), `placeholder`, `editing`, `onClose`, `onChanged`.

#### `type Problem` ve `const problems`
`json`, `name`, `conflict`, `full`, `failed` ve mesajları.

#### `function ValueEditor(...)`
Mount'ta bir effect içinde `showModal` ile açılan bir `<dialog>`. Metin alanı değerin güzel biçimlendirilmiş (pretty) JSON'unu gösterir. İç `send(path, body)`, `${endpoint}/${path}` adresine `{...target, ...body}` POST eder; başarı `onChanged` çağırır ve kapatır. Hata eşlemesi: gövde hatası `storage_full` -> full, 409 -> conflict, 400 -> name, aksi halde failed. İç `save()` metni ayrıştırır (geçersiz JSON json sorununu gösterir ve hiçbir şey göndermez) ve `send("set", { [field]: name.trim(), value, version })` çağırır; `version` okunan sürümdür (yeni bir değer için 0, bu "yalnızca oluştur" demektir), böylece panel oyunun yaptığı bir kaydın üzerine sessizce yazmaz. Mevcut girdilerde yalnızca bir başlık ve sürüm gösterilir (isim değiştirilemez); ayrıca `ConfirmDialog` üzerinden soran ("a deleted value can't come back") ve sonra `send("delete", ...)` çağıran Delete vardır. Cancel pencereyi kapatır; `onClose`, yerel close olayından tetiklenir.
Tuzak: pencerenin state'i bir kez başlatılır, bu yüzden bir üst bileşen başka bir girdiyi düzenlemek için onu yeniden mount etmeli (veya key'ini değiştirmeli).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `maxRules` (access-rules) | 200 | Bir erişim formundaki en fazla isim kuralı |
| `maxRules` (module-limits) | 10 | Modül başına en fazla hız sınırı kuralı |
| `defaultRule` | ip, 60 sn pencere, 100 istek, engel 300 sn | Yeni bir hız kuralı |
| `maxSeconds` (exclusive-switch) | 30 gün | Kilit açılmadan önceki en uzun bekleme |
| `units` | saat 3600, gün 86400 | Bekleme birimleri |
| `refreshMs` (usage-panel) | 2000 | Kullanım sorgulaması (polling) |
| `warnAt` | 80 | "Almost full" gösterilen yüzde |
| activity polling | 60 000 ms | Metrik sorgulaması |
| `kRanges` | 24h, 7d, 30d | Grafik aralıkları |
| `leaveMs` | 180 | Code/Kumi anahtarının solma süresi |
| `starters` | plugin rpc, loop tick, room room.join | Tür başına ilk Kumi düğümü |
| editor tab size | 2 | CodeMirror girintisi |
| name box `maxLength` | 256 | Kural ve değer isimleri |
| delete delay text | 60 gün | DeleteGame'de gösterilir (sunucu değeri belirsiz) |
| Kumi `minZoom` | 0.2 | En düşük tuval yakınlaştırması |
| API routes called | /api/game/module, limits, usage, metrics, delete, mail, mail/templates, /api/games/keep | Sunucu tarafı, bu parçanın dışında |

## Dikkat edilecek tuzaklar

- `layout.tsx` bir oyunu `<fieldset disabled>` ile kilitler. Bir oyun sayfasının içine konan her yeni denetim, kilitli bir oyun için bununla devre dışı kalır. Yine de çalışması gereken her şey (`KeepOpen` gibi) onun dışında durmalıdır.
- Birçok bileşen props'larını yalnızca ilk state için okur (`AccessRules`, `ModuleLimitsEditor`, `ValueEditor`, `ScriptArea`, `KumiArea`, `CodeArea`). Props'ları sonradan değiştirmek onları güncellemez; bir `key` ile yeniden mount edin.
- `ModuleSettings.save` istekleri zincirler. Zincirin dışında yeni fetch'leri beklemeyin (await), yoksa "son tıklama kazanır" kuralı bozulur.
- `ExclusiveSwitch.send` tüm modül yapılandırmasını yeniden gönderir; bir modülün yapılandırmasına yeni bir alan eklerseniz onu hem buraya hem `ModuleSettings.save`'e eklemelisiniz, yoksa diğer çağrı onu sıfırlar.
- `completions.ts` sandbox'ın elle yazılmış bir kopyasıdır. Luau sandbox'ına eklenip buraya eklenmeyen bir fonksiyon basitçe önerilmez; burada listelenip sandbox'ta olmayan bir fonksiyon önerilir ve çalışma zamanında (run time) başarısız olur.
- Send mail düğümü, şablon seçildiği andaki parametre adlarını tutar. Sonradan eklenen ya da adı değişen bir parametre düğüme ancak üstündeki düğmeyle girer, o zamana kadar e-posta `missing_param` ile reddedilir.
- Send mail düğümü, şablonu bir dili kaybetse de o dili tutar. E-posta o zaman, şablon ne diyorsa, ya ilk dilde gider ya da `no_language` ile hiç gitmez.
- `starters` iki kez vardır (`script-area.tsx` ve `kumi-area.tsx`) ve aynı değerleri taşır; ikisini de uyumlu tutun.
- Tarayıcı modu geçişleri: WebTransport ve WebSocket'ten en az biri açık kalmalıdır.
- Kurallardaki ve değerlerdeki isimler yalnızca harf, rakam ve `_ - . :` kullanır; aksi halde sunucu 400 döner.
- `ValueEditor` okuduğu sürümle yazar; 409, oyunun onu değiştirdiği anlamına gelir ve kullanıcı yeniden açmalıdır.
- Sayı girişleri `valueAsNumber` kullanır, bu yüzden boş bir kutu NaN verir.
- `game.module.css` ve `kumi.module.css` dosyaları (aynı klasörde, bu parçada değil) bu bileşenleri biçimlendirir: `game.module.css` kabuğu, menü içeriğini, kartları, modalı, anahtarları, kuralları, ölçeri ve grafikleri kapsar; `kumi.module.css` Kumi tuvalini, paleti, düğümleri, pinleri ve paneli, ayrıca şablonu değişen düğümün üstündeki düğme olan `.refresh`'i kapsar.

## Nasıl değiştirilir

1. Düzenleyici önerilerine yeni bir Luau fonksiyonu eklemek: `completions.ts` içinde doğru üye listesine bir `call(...)` girdisi ekleyin (örneğin `storageMembers`); yeni bir ad alanıysa onu `sharedMembers`'a ekleyin, `shared`'a bir anahtar ekleyin ve (yalnızca room'a özel ise) `kinds.room.members`'a ekleyin.
2. Bir modülün ayarlarına yeni bir sekme eklemek: o modülün ayar dosyasında `ModuleSettings`'e `extra={{ label, panel }}` verin; panel, kaydettikten sonra çağıracağı bir `onSaved` geri çağrısı (callback) alır.
3. Bir modül için yeni bir erişim kuralı formu eklemek: `AccessRules`'ı kendi `endpoint`, `field`, `options` ve metinleriyle çizin ve pencereyi değişmiş olarak işaretleyen bir `onSaved` verin.
4. Grafik eklemek: `ActivityPanel` içine bir `chart(title, lines, format)` çağrısı ekleyin; alan anahtarı `/api/game/metrics`'in döndürdüğü noktalarda bulunmalıdır.
5. Oyun yan menüsüne öğe eklemek: modülü `lib/modules` içine ekleyin (`group`, `path`, `id` ve `label` ile `gameModules`); `GameMenu` kendini kurar. Sabit bir öğe için onu `game-menu.tsx` içindeki ilk veya son gruba ekleyin.
