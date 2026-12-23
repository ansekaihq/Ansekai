# frontend-dashboard-game-rooms — bölüm 1: Rooms sayfaları (liste, şablon editörü, ayarlar, hileler)

## Bu bölüm nedir

Ansekai, oyun backend platformudur. Bir **oyunun** sahibi, onu yönetmek için bir web paneli (`Ansekai/frontend` içindeki bir Next.js uygulaması) kullanır. Bu bölüm, bir oyunun panelindeki **Rooms** kısmıdır ve `/dashboard/games/[gameId]/rooms` altında bulunur.

**Oda** (room), oyuncuların katıldığı çalışan bir maç, lobi veya dünyadır. **Şablon** (template) odaların tarifidir: Luau kodu (Luau = betik dili; Kumi = bu kodu üretebilen görsel grafik editörü), bir tick hızı (oda kodunun saniyede kaç kez çalıştığı), bir oyuncu sınırı, bir ömür, bağlantı ayarları ve isteğe bağlı bir **dünya** (world; Unity veya Godot'tan dışa aktarılmış fizik/çarpışma sahnesi). Her oda şablon kodunun kendi kopyasını çalıştırır. **Node**, oda çalıştıran bir sunucu makinesidir; **bölge** (region) node'ların bulunduğu yerdir. Buradaki **plugin** yalnızca şablonlar için yeniden kullanılan görsel bir kart stilidir.

Bölümde iki sayfa vardır. Liste sayfası (`rooms/page.tsx` + `room-list.tsx`) açık odaları, şablonları, yakın zamanda kapanan odaları, hile raporlarını ve logları gösterir ve her 2 saniyede bir yenilenir. Editör sayfası (`rooms/[templateId]/page.tsx` + `template-editor.tsx`) IDE benzeri bir ekrandır: solda kod, sağda yan kartlar (tick hızı, bağlantı, dünya, eşleştirme, sürümler, silme). Tüm dosyalar yalnızca ön yüzdür (front end); asıl iş `/api/game/...` altındaki API rotalarında yapılır; bunlar frontend klasöründe değildir, `next.config.ts` onları C++ backend'ine yönlendirir (rewrite) (rooms rotaları `Ansekai/backend/src/rooms/routes.cpp` içinde bulunur).

## Baştan sona nasıl çalışır

```
/dashboard/games/G/rooms   (page.tsx, server)
   getGame(G) -> RoomList (client)
      GET /api/game/rooms?id=G   every 2 s  -> templates, open, recent, logs, plan, tickRates, regions
      "+ New template" -> POST /api/game/rooms/templates/create -> router.push(.../rooms/<id>)
      "Open a room"    -> POST /api/game/rooms/open
      "Close"          -> POST /api/game/rooms/close
      <CheatList>      -> GET /api/game/rooms/cheats?id=G

/dashboard/games/G/rooms/T   (page.tsx, server)
   TemplateEditor (client)
      GET /api/game/room-template?id=G&templateId=T
      Save draft -> POST .../templates/save
      Publish    -> save, then POST .../templates/publish
      Go back    -> POST .../templates/rollback
      Delete     -> POST .../templates/delete
      <ConnectionSettings> and <WorldSettings> -> POST .../templates/save (partial body, instant)
      <SyncedObjects>                           -> the same with syncObjects, from its own Save objects
```

Taslak (draft) ile yayın (publish) farkı: kaydetmek yalnızca bir taslak saklar. Yayınlamak numaralı bir sürümü canlıya alır; yeni odalar onu kullanır, açık odalar eski kodlarıyla çalışmaya devam eder. `liveVersion === null` hiç yayınlanmadığı anlamına gelir ("Draft" olarak gösterilir).

## Dosyalar

### `rooms/page.tsx` — oda listesi için sunucu sayfası

Bir sunucu bileşeni (server component). `metadata` dışa aktarır (başlık "Rooms · Ansekai").

#### `Rooms({ params })` (özel async fonksiyon)
`params`'ı bekler (Next.js'te bir promise), `@/lib/auth` içinden `getGame(gameId)` çağırır. Oyun bulunamazsa (veya kullanıcıya ait değilse) `redirect("/dashboard")` çağırır. Aksi halde başlığı, bir alt başlığı ve `<RoomList gameId={game.id} />` bileşenini çizer. Yalnızca `RoomsPage` tarafından çağrılır.

#### `RoomsPage` (varsayılan dışa aktarım)
Rota bileşeni. Bekleme (await) yaptığı için `Rooms`'u `<Suspense fallback={null}>` içine sarar. Parametre tipi üretilmiş `PageProps<"/dashboard/games/[gameId]/rooms">` tipidir.

### `rooms/room-state.tsx` — ortak tipler ve küçük biçimlendirme yardımcıları

React yok, yalnızca tipler ve saf fonksiyonlar (pure functions) var. `room-list.tsx`, `template-editor.tsx`, `connection-settings.tsx` tarafından kullanılır.

#### `RoomConnection` (tip)
Oyuncuların odalara nasıl ulaştığı: `mode` (`websocket`, `webtransport`, `tcp`, `udp`), `delivery` (`reliable`, `reliable_unordered`, `sequenced`, `unreliable`; yalnızca UDP için önemlidir), `encryption` ve `keyExchange` (serbest metinler, `@/lib/modules` içindeki id'ler).

#### `RoomTemplate` (tip)
Bir şablon satırı: `id`, `name`, `tickRate`, `maxPlayers`, `emptyClose` (boş bir odanın kapanmasına kadar geçen saniye, veya `null` = asla), `lifetime` (saniye), `liveVersion` (`null` = taslak), `updatedAt`, `connection`, `matchSize`, `matchWait` (saniye), `playersOpen` (oyuncular oyun istemcisinden oda oluşturabilir mi).

#### `RoomRecord` (tip)
Bir oda: `id`, `template` (ad), `node` (sunucu adresi), `region`, `tickRate`, `players`, `createdAt`, `closesAt`, `closedAt` (açıkken null), `closeReason`.

#### `RoomPlan` (tip)
Hesabın planının sınırları: `maxTickRate`, `maxRooms` (aynı anda açık oda sayısı).

#### `duration(seconds)`
Saniyeyi metne çevirir. 60'ın altında: `"45 s"`. 3600'ün altında: yuvarlanmış dakika, `"5 min"`. Aksi halde saat, tam sayı veya bir ondalıklı: `"2 h"`, `"1.5 h"`. Örnek: `duration(90)` `"2 min"` döndürür (1.5'in Math.round'u). Yan etkisi yoktur. Çağıranlar: `timeLeft`, `room-list.tsx`, `template-editor.tsx`. Not: 60'ın altındaki saniyeler yuvarlanmaz, bu yüzden kesirli bir değer olduğu gibi yazdırılır.

#### `timeLeft(closesAt, now)`
ISO tarihi `closesAt` ile `now` (ms; sayfa saati kontrol etsin diye dışarıdan verilir) arasındaki saniye, `Math.round` ile tam saniyeye yuvarlanır, 0'ın altına inmez, sonra `duration`'dan geçer. "Tarayıcının saatiyle ilerler": yalnızca `now` state'i kadar günceldir; bu state'i `RoomList` her yüklemede günceller.

#### `nodeName(node)`
Bir node adresi (URL) alır ve `new URL(node).host` ile host kısmını döndürür. Metin bir URL değilse olduğu gibi geri verir (try/catch).

#### `reasons` (özel sabit)
Backend'den gelen kapanış nedeni metinlerini güzel metinlere eşleyen harita: `code`, `panel`, `empty`, `lifetime`, `"the game is stopped"`, `"the server stopped"`, `"the game is gone"`.

#### `closeReason(reason)`
null/boş için `""` döndürür. Aksi halde eşlenen metni döndürür; neden `"error: "` ile başlıyorsa `"Error: <geri kalan>"` döndürür; bilinmeyen nedenler olduğu gibi gösterilir.

### `rooms/room-list.tsx` — Rooms sayfasının gövdesi (client)

Büyük istemci bileşeni. Listeyi yoklar (poll), şablon oluşturur, odaları açar ve kapatır. Şablon editörünün connection-settings dosyasından `modeLabels`, `@/lib/starter-code` içinden `roomStarter` (başlangıç Luau kodu), ayrıca `ConfirmDialog`, `Select`, `timeAgo`, `toneOf` (bir metinden sabit bir renk üretir) içe aktarır.

#### `Log` (tip)
`{ template, failed, message, at }`: bir odanın bir log satırı (açılışlar, kapanışlar, hatalar, `ansekai.log` satırları).

#### `refreshMs` (sabit)
`2000`. Yoklama (poll) aralığı.

#### `problems` (sabit)
Backend hata kodlarını mesajlara eşler: `name_taken`, `invalid_name`, `invalid_tick_rate`, `tick_rate_over_plan`, `too_many_templates` (oyun başına 50), `template_not_published`, `too_many_rooms`, `invalid_lifetime`, `invalid_data` (JSON değil veya 12 KB'tan büyük), `region_not_allowed`, `region_unavailable`. Bilinmeyen kodlar "Couldn't do that. Try again." mesajına düşer.

#### `RoomList({ gameId })`
State: `templates` (yüklenene kadar null), `open`, `recent`, `logs`, `plan`, `rates` (izin verilen tick hızları), `regions`, `region`, `now`, `onlyErrors`, `failed`, `name`, `rate` (varsayılan 8), `chosen`, `lifetime`, `data`, `closing`, `pending`, `problem`, `message`. İki `<dialog>` ref'i: `creating` ve `opening`. Türetilenler: `shownLogs` (`onlyErrors` ile süzülmüş) ve `published` (canlı sürümü olan şablonlar; yalnızca bunlar oda açabilir).

- `load(signal?)`: GET `/api/game/rooms?id=...`. OK olmayan bir cevapta hata fırlatır. Tüm state'i doldurur, `now`'ı ayarlar, `failed`'i temizler.
- `useEffect`: `read`'i bir kez timeout 0 ile çalıştırır, sonra her `refreshMs`'de bir; temizleme (cleanup) iki zamanlayıcıyı da temizler ve fetch'i iptal eder. AbortError yok sayılır; diğer hatalar `failed`'i ayarlar.
- `post(path, body)`: `/api/game/rooms/<path>` adresine `gameId` eklenmiş olarak POST yapar; `{ response, answer }` döndürür, burada `answer` ayrıştırılmış JSON veya null'dır.
- `create(event)`: "New template" formunun gönderimi (submit). Kırpılmış `name`, `tickRate: rate` ve `source: roomStarter` ile `templates/create` gönderir. Ad girişinin `maxLength` değeri 64'tür (sunucu da 64'ü kontrol eder). Bu diyalogdaki tick çipleri plan sınırının üstünde devre dışıdır (plan henüz yüklenmediyse 128). Başarıda önce diyaloğu kapatır (açık bir modal sonraki sayfayı engellerdi), adı temizler ve yeni id'nin editörüne `router.push` yapar. Başarısızlıkta bir `problems` mesajı gösterir.
- `startOpening(template?)`: "Open a room" diyaloğunu hazırlar ve gösterir: seçili şablon (argüman veya ilk yayınlanmış olan), ilk bölge, boş ömür ve veri, sorun yok.
- `openRoom(event)`: `data` boş değilse JSON olarak ayrıştırır (geçersizse `invalid_data` ayarlar ve durur; 12 KB sınırını sunucu kontrol eder). `template`, `region`, `lifetime` (dakika saniyeye çevrilir, veya "şablonunkini kullan" için null) ve isteğe bağlı `data` ile `open` gönderir. Başarıda diyaloğu kapatır ve yeniden yükler. Oda kodu veriyi `ansekai.room.data` olarak okur.
- `closeRoom(room)`: onay diyaloğunu kapatır, `roomId` ile `close` gönderir; başarısız olursa "That room has closed already." gösterir; yeniden yükler.

Çizim (render) şunları içerir: bir plan ipucu (izin verilen oda ve tick sayısı; "a room is paid like a loop, by its memory, its code time and its ticks"), hata satırları, **Open rooms** kartı (satır: şablon, kısa id, bölge ve node host'u, oyuncular ve tick hızı, kalan süre, Close düğmesi), **Templates** ızgarası (durumu "Draft" / "Ready" / "N open" olan kart, tick, oyuncu, ömür, bağlantı modu, boşken kapanma kuralı, yayınlanmışsa bir Open düğmesi ve bir "+ New template" kartı), nedeni gösteren **Closed lately** kartı, `<CheatList>`, All / Errors geçişli **Logs** konsolu, kapatma için `ConfirmDialog` ve iki diyalog. Bölge seçimi yalnızca birden fazla bölge varsa görünür; boş bir bölge adı "This server" olarak gösterilir. Uç durum: hiçbir şey yayınlanmamışken "+ Open a room" düğmesi devre dışıdır.

### `rooms/cheat-list.tsx` — hile şüphelileri (client)

#### `Report` ve `Suspect` (tipler)
`Report`: bir ihlal (`at`, `template`, `room`, `player`, `object` sayı, `kind`, `by` kuralın kaç metre ötesine geçildiği, `suspicion` 0 ile 1 arası, `kicked`). `Suspect`: raporları (`reports`), en yüksek şüphesi (`worst`), son zamanı (`last`) ve `kicked` bilgisi olan bir oyuncu.

#### `kinds` (sabit)
Etiketler: `wall` "Through a wall", `inside` "Inside a wall", `speed` "Too fast", `teleport` "A jump", `float` "Floating". Bilinmeyen türler olduğu gibi yazdırılır.

#### `CheatList({ gameId })`
Mount olunca `/api/game/rooms/cheats?id=...` adresini bir kez çeker (yoklama yok; hatalar kartı sadece gizli bırakır). Raporları `player` alanına göre şüphelilere gruplar (ad `body.players`'tan, yoksa `Guest <ilk 8 karakter>`), en yüksek şüpheyi, en son zamanı ve herhangi bir raporun atılmayla (kick) sonuçlanıp sonuçlanmadığını izler. En yüksek şüpheye göre azalan sıralar. Yüklenene kadar null döndürür. Hiç yoksa bir açıklama gösterir; aksi halde her şüpheli için bir satır gösterir (renkli işaret, ad, rapor sayısı, bir ölçer çubuğu, en yüksek değer, bir Kicked etiketi) ve bu satır (`opened` state'i, aynı anda yalnızca biri) raporlarına doğru genişler. Yalnızca şablonunun dünyası olan odalar rapor üretir. `RoomList` tarafından çağrılır.

### `rooms/[templateId]/page.tsx` — editör için sunucu sayfası

`metadata` dışa aktarır (başlık "Room template · Ansekai"). `Editor({ params })` `gameId` ve `templateId`'yi bekler ve `<TemplateEditor key={templateId} ...>` çizer; `key`, şablon değişince editörün tüm state'ini sıfırlar. `TemplatePage` (varsayılan dışa aktarım) onu `Suspense` içine sarar. Oyunu kendisi kontrol etmez (belirsiz: erişime o zaman API karar verir; yükleme başarısız olursa editör listeye yönlendirir).

### `rooms/[templateId]/template-editor.tsx` — IDE benzeri şablon ekranı (client)

#### `Template` ve `Settings` (tipler)
`Template` = `RoomTemplate` artı `source`, `graph` (Kumi grafiği, şekli bilinmiyor), `versions` (`{version, createdAt}` listesi), `world`, `kickSuspicion`, `interestRadius`, `syncObjects`. `Settings`, yan panelin düzenlediği ve kodla birlikte kaydettiği şeydir: `tickRate`, `maxPlayers`, `lifetimeMinutes`, `emptyClose`, `matchSize`, `matchWait`, `playersOpen`.

#### `problems` (sabit)
Hata kodu mesajları: `invalid_tick_rate`, `tick_rate_over_plan`, `invalid_max_players` (1 ile 1000), `invalid_lifetime` (10 saniye ile bir gün), `invalid_empty_close`, `invalid_match_size` (1 ile 1000), `invalid_match_wait` (0 ile 600 sn), `template_not_published`, `too_many_rooms`.

#### `settingsOf(item)`
Bir `RoomTemplate`'i `Settings`'e çevirir (ömür saniyesi 60'a bölünüp dakikaya çevrilir).

#### `TemplateEditor({ gameId, templateId })`
Veriyi state'te (`item`, `plan`, `rates`, `settings`, `start`, `notice`, `problem`, `pending`, `changed`, `asking`, `startGraph`, `drawing`) ve yeniden çizime neden olmaması gereken ref'lerde (`text` güncel kod, `drawn` güncel Kumi grafiği, `current` güncel ayarlar) tutar. İç fonksiyonlar:

- `post(path, body)`: `/api/game/rooms/<path>` adresine `gameId` ve `templateId` ile POST yapar; `{ response, answer }` döndürür.
- `load()`: GET `/api/game/room-template`. Başarısız olursa `router.replace` ile listeye geri döner ve null döndürür. Aksi halde item, plan, tick hızlarını ayarlar, şablonu döndürür.
- `useEffect`: mount olunca bir kez yükler (timeout 0), `source`'u `text`'e kopyalar, `graph`'ı `readGraph` ile ayrıştırır, `drawing`/`startGraph`/`settings`/`start` değerlerini ayarlar. Hatalar yutulur.
- `change(next)`: `current` içine birleştirir, state'i günceller, `changed`'i ayarlar. Ayarlar yüklenene kadar yok sayılır.
- `save()`: kaynak, grafik ve tüm ayarlarla `templates/save` gönderir (`lifetime` = dakika çarpı 60, yuvarlanmış). Başarısızlıkta bir `problems` mesajı ayarlar. true/false döndürür.
- `act(work)`: `pending`'i ayarlayan, sorunu ve bildirimi temizleyen, `work`'ü çalıştıran, fırlatılan hatayı "Can't reach the server..." mesajına çeviren ve `pending`'i temizleyen sarmalayıcı. `pending` iken düğmeler devre dışıdır.
- `saveNow()`: kaydeder, sonra "Saved." bildirimini gösterir ve yeniden yükler. Ayrıca editörün kaydet kısayoluna bağlıdır (`ScriptArea`'nın `onSave`'i).
- `publish()`: önce kaydeder; tamamsa `templates/publish` gönderir. Bir `code_error` cevabı `answer.message` içindeki derleyici mesajını gösterir. Sonra yeniden yükler.
- `rollback(version)`: `version` ile `templates/rollback` gönderir; "Version N is live again." Aynı code_error işlemesi.
- `openRoom()`: şablon adıyla `/api/game/rooms/open` adresine gönderir (doğrudan gönderdiğine, `post` üzerinden geçmediğine dikkat). Başarı, kullanıcıya Rooms sayfasına bakmasını söyler.
- `remove()`: onayı kapatır, `templates/delete` gönderir ve başarıda listeye `router.push` yapar.

Çizim: yüklenene kadar null döndürür. Solda: bir çubuk (geri bağlantısı, canlıysa yeşil noktalı `name.luau`, "Not saved yet" veya bildirimi gösteren bir durum satırı, Save draft, Publish) ve `ScriptArea` (ortak kod editörü, `kind="room"`; `onChange`'i metni ve grafiği ref'lerde tutar ve değişti diye işaretler). Bir Kumi grafiği çizildiğinde `lightConsole` sınıfı kullanılır. Sağ taraftaki kartlar: **Room** (tick çipleri `plan.maxTickRate` üstünde devre dışı, en fazla oyuncu, ömür dakikası, boşken kapanma onay kutusu varsayılan 30 sn ve saniye alanı, açıklayıcı ipucu, yayınlanana kadar devre dışı "Open a room" düğmesi), **Connection** (`ConnectionSettings`'i gömer, hemen kaydedilir), `WorldSettings`, `SyncedObjects`, **Matching** (eşleşme boyutu, en uzun bekleme, oyuncular oda açabilir), **From Luau** (`ansekai.rooms.create`, `rooms.add`, `rooms.current()`, `rooms.join(id)` hakkında ipucu), **Versions** (Live etiketi veya Go back olan liste) ve `ConfirmDialog`'lu **Delete**. Sayı girişleri NaN olursa 1'e döner (matchWait 0'a döner). Room ve Matching kartlarında değiştirilen ayarlar yalnızca Save draft veya Publish ile kaydedilir; Connection ve World kartları hemen, Synced objects kendi düğmesiyle kaydeder.

### `rooms/[templateId]/connection-settings.tsx` — bağlantı diyaloğu

#### `tabs` (sabit)
İki sekme: `connection`, `security`.

#### `roomModes` (sabit)
`@/lib/modules` içindeki `modes`, `http` olmadan (bir oda oyuncularla sürekli konuşur ve HTTP sunucudan istemciye veri itemez).

#### `modeLabels` (dışa aktarılan sabit)
Görünen adlar: WebSocket, WebTransport, TCP, UDP. Editör ve liste tarafından kullanılır.

#### `ConnectionSettings({ gameId, templateId, connection, onSaved })`
Modal bir `<dialog>` açan bir dişli düğmesi. State: `selected`, `tab`, `error`; ref'ler `dialog`, `saving` (bir promise zinciri), `saved` (son onaylanan değer). `overTls` websocket ve webtransport için true'dur.
- `save(change)`: seçimi hemen gösterir (iyimser, optimistic), sonra `/api/game/rooms/templates/save` adresine POST'u (gövde: gameId, templateId, tüm `connection`) `saving` üzerine zincirler; böylece kaydetmeler birbiri ardına çalışır ve son tıklama kazanır. Başarıda `saved`'i günceller ve `onSaved`'i çağırır. Başarısızlıkta `selected`'ı `saved`'e geri alır ve "Couldn't save that. Try again." gösterir.
- `clickBackdrop(event)`: tıklama hedefi dialog elemanının kendisi (arka plan, backdrop) ise diyaloğu kapatır.

Connection sekmesi: mod seçilir; Delivery bloğu yalnızca UDP için açılır. Bir tarayıcıda TCP/UDP yoktur, bu yüzden onlar için WebSocket kullanır. Security sekmesi: TLS modları için yalnızca bir ipucu gösterilir (WebTransport, HTTPS portunun sertifikasıyla QUIC TLS kullanır; WebSocket, istemci destekliyorsa kuantum güvenli bir anahtarla TLS kullanır); TCP ve UDP için Encryption ve Key exchange seçenekleri gösterilir. Yeni oturumlar bu ayarları kullanır; odalardaki mevcut oyuncular kendi ayarlarını korur.

### `rooms/[templateId]/world-settings.tsx` — dünya, atma ve ilgi ayarları

#### `TemplateWorld` (dışa aktarılan tip)
`{ id, name, version, liveVersion } | null`.

#### `WorldSettings({ gameId, templateId, world, kickSuspicion, interestRadius, onSaved })`
Mount olunca `/api/game/worlds?id=` adresinden dünyaları yükler. `World` tipini `../../worlds/world-list` içinden içe aktarır. Bir dünya ayarlıysa dünya sayfasına bir "View" bağlantısı gösterir. "No world" ve `version > 0` olan (en az bir kez yayınlanmış) dünyaları içeren bir `Select` sunar.
- `save(change)`: `worldId`, `kickSuspicion` veya `interestRadius` ile (yalnızca değişen alan) `templates/save` POST eder. Başarısızlıkta "It couldn't be saved." gösterir. Başarıda seçilen dünyayı hesaplar ve `onSaved`'i çağırır. Not: farklı bir dünya seçildiğinde `liveVersion` null olur (yalnızca aynı dünya için korunur).
- İpuçları durumu anlatır: dünya yok (hareketler kontrol edilmez), henüz yayınlanmamış, canlı sürüm en sonuncudan eski veya tamamen canlı (sunucu, senkronize edilen bir nesnenin her hareketini ona karşı kontrol eder).
- Kick onay kutusu (açılınca varsayılan 0.9) ve 0.05 ile 0.99 arası bir sayı; yalnızca 0 ile 1 arasında kesinlikle (strictly) yer alan değerler kaydedilir. Onay kutusu yalnızca bir dünya ayarlıysa görünür.
- Interest radius onay kutusu (varsayılan 50; kick onay kutusunun aksine dünya olmasa bile görünür) ve 1 ile 10000 arası metre; aralık dışı değerler kaydedilmez. Yarıçap içindeki nesneler oyuncunun ekranında oluşturulur, daha uzaktakiler kaldırılır; ipucu, nesnesi olmayan bir oyuncunun hiçbir şey görmediğini söyler ve `ansekai.room.spectate`'i anar.

### `rooms/[templateId]/synced-objects.tsx` — sunucunun senkronlanan her prefab'ı neyle denetlediği (client)

#### `SyncObject` (dışa aktarılan tip)
Tek bir kayıt: `prefab` ve söylediği kadarıyla `shape` (`kind`, `radius`, `height`, `size`), `center`, `maxSpeed`, `step`, `skin`. Backend'in `syncObjects`'i ile aynı JSON.

#### `kinds`, `most` (sabitler)
Seçim kutusunun şekilleri (kapsül, kutu, küre) ve en fazla 64 kayıt.

#### `SyncedObjects({ gameId, templateId, objects, onSaved })`
**Synced objects** kartı. Listenin bir taslağını (`draft`) ve hangi kaydın açık olduğunu tutar. **Add**, ayakları üstünde duran 6 m/s'lik bir kapsül ekler ve açar. Taslak kaydedilmiş olandan farklıysa **Save objects** ve **Undo** görünür. `save()` adları kırpar, boş olanı ve iki kez geçeni reddeder ve bütün listeyi `syncObjects` olarak `templates/save`'e gönderir; aralıkları backend yeniden denetler. Yeni odalar onu yayın olmadan alır. İpucu, bir kayıt olduğunda her prefab'ın bir kayda ihtiyaç duyduğunu söyler.

#### `Entry` (özel)
Tek bir prefab: adını, şeklini ve hızını gösteren, alanlarını açan bir satır. Hangi boyut alanlarının göründüğü şekle bağlıdır.

#### `NumberInput`, `NumberField`, `VectorField` (özel)
Bir sayı için metin alanı. Yazılan olduğu gibi kalır (`0.4`'e giderken `0.`, virgül nokta sayılır), yalnızca aralıktaki bir sayı `onChange` ile ilerler ve alandan çıkınca son geçerli olan görünür. `VectorField` x, y ve z için bunlardan üç tanesidir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `refreshMs` (room-list) | 2000 | ms cinsinden liste yoklama aralığı |
| yeni şablon varsayılan tick hızı | 8 | `RoomList` içindeki `rate` state'i |
| oyun başına şablon | 50 | `too_many_templates` hatası (sunucu) |
| en fazla oyuncu | 1 ile 1000 | giriş ve sunucu kontrolü |
| ömür | 1 ile 1440 dk | sunucuda 10 sn ile bir gün |
| boşken kapanma | 1 ile 86400 sn, varsayılan 30 | `null` açık kalır demektir |
| eşleşme boyutu / bekleme | 1 ile 1000 / 0 ile 600 sn | eşleştirme |
| kick şüphesi | 0.05 ile 0.99, varsayılan 0.9 | 0 ile 1 |
| ilgi yarıçapı | 1 ile 10000 m, varsayılan 50 | |
| senkronlanan nesneler | 64 prefab | yarıçap, yükseklik ve boyut 20 m'ye, hız 0.1 ile 1000 m/s, basamak 2'ye, skin 0.5'e kadar |
| açılan oda verisi | JSON, en fazla 12 KB | `invalid_data` |
| plan sınırları | `maxTickRate`, `maxRooms` | `RoomPlan`'dan; sınırın üstündeki çipler devre dışı; yedek olarak 128 kullanılır |

## Tuzaklar

- Room ve Matching kartlarının değerleri yalnızca Save draft veya Publish ile kaydedilir; Connection ve World hemen, Synced objects kendi düğmesiyle, hepsi kısmi gövdelerle kaydeder. Hepsi aynı `templates/save` rotasına gider, bu yüzden sunucu kısmi gövdeleri kabul etmelidir.
- `ConnectionSettings` kaydetmeleri bir promise zinciriyle sıraya dizer; bunu koruyun, yoksa hızlı tıklamalar yarışır (race).
- Publish önce kaydeder; kaydetme başarısız olursa hiçbir şey yayınlanmaz.
- `TemplateEditor` `templateId` ile anahtarlanmıştır (keyed); key'i kaldırırsanız eski state şablonlar arasında sızar.
- Editör kodu ve ayarları ref'lerde tutar; düzenlemeler için yeniden çizimi tetikleyen tek şey `setChanged`'dir.
- Editördeki `openRoom` doğrudan fetch yapar ve `post`'u kullanmaz, bu yüzden `templateId` değil `template` (ad) gönderir.
- `Select` ve diyaloglar: `router.push`'tan önce bir `<dialog>`'u her zaman kapatın, yoksa sonraki sayfayı engeller.
- `problems` içindeki hata metinleri backend kodlarıyla birebir eşleşmelidir; iki kopya vardır (liste ve editör).
- Hile raporları yenilenmez; yenilerini görmek için sayfayı yeniden yükleyin.

## Nasıl değiştirilir

1. Yeni bir şablon ayarı eklemek: alanı `RoomTemplate`'e (`room-state.tsx`), `Settings`'e ve `settingsOf`'a, `save()` gövdesine ve `template-editor.tsx` içine yeni bir girişe ekleyin; hata kodunu `problems`'a ekleyin; backend rotası `templates/save` ve `/api/game/room-template` bunu işleyebilmelidir.
2. Yeni bir kapanış nedeni eklemek: `room-state.tsx` içindeki `reasons`'a ekleyin.
3. Yeni bir hile türü eklemek: `cheat-list.tsx` içindeki `kinds`'a ekleyin.
4. Yeni bir bağlantı modu eklemek: `@/lib/modules` içindeki `modes`'a, `RoomConnection["mode"]` birleşimine (union) ve `modeLabels`'a ekleyin.
5. Listenin yenilenme hızını değiştirmek: `room-list.tsx` içindeki `refreshMs`'i düzenleyin.
