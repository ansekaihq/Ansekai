# frontend-dashboard-game-plugins — bölüm 1: panelde bir oyunun Plugins sayfaları

## Bu bölüm nedir

Ansekai bir oyun backend'idir (sunucu tarafı). Bir oyun geliştiricisi, Ansekai panelinde (Next.js ve React ile yazılmış web sitesi paneli) bir "oyun"un sahibidir. "Plugin", oyuncunun cihazında değil Ansekai sunucusunda çalışan bir Luau kod parçasıdır (Luau, küçük ve güvenli bir betik dilidir). Oyun onu çağırır, bu yüzden oyuncular onu değiştiremez ya da etrafından dolaşarak hile yapamaz. Plugin'ler üç tür işleyici (handler) sunabilir: `rpc` (arayüzde "call" olarak görünür: oyunun adıyla çağırdığı bir fonksiyon), `hook` (arayüzde "event" olarak görünür: `player.registered`, `player.signed_in` ya da `player.verified` gibi bir şey olduğunda çalışır) ve `job` (arayüzde "timer" olarak görünür: her N saniyede bir çalışır).

Bu bölüm, o özelliğin ön yüzüdür; `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins` klasöründe bulunur. İki ekran vardır. Liste ekranı (`/dashboard/games/<gameId>/plugins`) oyunun tüm plugin'lerini kart olarak, birkaç sayıyı (canlı plugin'ler, çalıştırmalar, hatalar, ortalama çalışma süresi), bir log konsolunu ve bir "New plugin" (Yeni plugin) penceresini gösterir. Editör ekranında (`/dashboard/games/<gameId>/plugins/<pluginId>`) bir kod editörü, bir "Try it" (Dene) test kutusu, plugin'in sunduklarının listesi, plugin'in kendi bağlantı ayarları, bir sürüm geçmişi ve kapat/sil düğmeleri bulunur.

Bu dosyaların hiçbiri veritabanıyla konuşmaz. Yalnızca `fetch` ile `/api/game/...` altındaki HTTP route'larını çağırırlar. Bu route'ların nerede durduğu bu klasörde yoktur (frontend `src` içinde `app/api` klasörü yoktur; `next.config.ts` içinde `/api/:path*` isteklerini `${backendUrl}/api/:path*` adresine ileten bir rewrite vardır, yani cevabı backend verir; her route'u hangi backend kodunun karşıladığı burada kontrol edilmedi). Kullanılan route'ların adları "Ayarlar, sabitler ve sınırlar" başlığı altında listelenmiştir.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/plugins            (page.tsx, server component)
   getGame(G)  -> not found? redirect /dashboard
   |-- PluginSettings  (client) -> ModuleSettings module="plugins"   (settings of the whole Plugins module)
   '-- PluginList      (client)
         every 10 s: GET /api/game/plugins?id=G   (plugins + logs)
                     GET /api/game/usage?id=G     (runs/errors/micros)
         "New plugin" -> POST /api/game/plugins/create -> router.push(.../plugins/<newId>)

/dashboard/games/G/plugins/P          (plugins/[pluginId]/page.tsx)
   PluginEditor key=P
     GET /api/game/plugin?id=G&pluginId=P   (the plugin with source, graph, versions, settings)
     GET /api/game/players?id=G             (for the test player picker)
     Save draft  -> POST /api/game/plugins/save
     Publish     -> save, then POST /api/game/plugins/publish, then reload
     Go back     -> POST /api/game/plugins/rollback {version}
     Turn on/off -> POST /api/game/plugins/enable
     Delete      -> POST /api/game/plugins/delete -> back to the list
     Run (test)  -> POST /api/game/plugins/test
     OwnSettings -> POST /api/game/plugins/settings  (+ ModuleSettings module="plugin:P")
```

Taslak (draft) ve canlı farkı: editördeki metin bir "taslak"tır. "Save draft" onu saklar. "Publish" numaralı bir sürüm oluşturur ve istemciler onu çalıştırmaya başlar. `liveVersion === null` olan plugin hiç yayımlanmamıştır ve "Draft" adıyla anılır. Yayımlanmış ama kapatılmış olan "Off" olur. Yayımlanmış ve açık olan "Live vN" olur.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/page.tsx` — listenin sunucu sayfası

Bir Next.js server component'idir. Tarayıcı başlığını "Plugins · Ansekai" yapar, oyunu sunucuda yükler ve başlık satırını, tek satırlık bir alt başlığı ve listeyi çizer.

#### `metadata`
Dışa aktarılan sabit. `title: "Plugins · Ansekai"` değerini ayarlar. Next.js bunu kendiliğinden okur.

#### `Plugins({ params })` (özel async bileşen)
`params`'ı bekler (bu Next.js sürümünde params bir Promise'tir) ve `gameId`'yi alır, sonra `@/lib/auth` içinden `getGame(gameId)` çağırır. Oyun yoksa (sizin değilse ya da silinmişse) `redirect("/dashboard")` çağırır. Aksi halde şunları çizer: `<h1>` "Plugins" ve `PluginSettings` içeren bir `titleRow` (`PluginSettings`'e `game.id`, `game.modules.plugins` ve `webSdk` verilir; `webSdk`, `game.sdks` içinde `"web"` varsa true olur), "Luau code that runs on your server, players can't change it or cheat around it." alt başlığı ve `PluginList`. Yalnızca `PluginsPage` tarafından çağrılır.

#### `PluginsPage({ params })` (varsayılan export)
Route bileşenidir. `Plugins` veri beklediği için onu `<Suspense fallback={null}>` içine sarar; beklerken hiçbir şey çizilmez. `PageProps<"/dashboard/games/[gameId]/plugins">` tipi, Next.js'in route'tan ürettiği global bir yardımcı tiptir.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/plugin-settings.tsx` — modül ayarlarının etrafındaki ince client sarmalayıcısı

Bir client component'tir (`"use client"`). Kendi yorumu neden var olduğunu açıklar: bir server component, bir client component'e fonksiyon geçiremez; bu yüzden Plugins modülü bu küçük client dosyasından geçer.

#### `PluginSettings({ gameId, config, webSdk })`
`../module-settings` içinden `<ModuleSettings gameId module="plugins" config webSdk />` döndürür. `ModuleSettings`, bir modülün ayarlarını açan dişli düğmesidir (bağlantı modu, teslimat, şifreleme, anahtar değişimi, SDK erişimi, hız sınırları, erişim listeleri). `config` bir `ModuleConfig`'tir (tip `@/lib/auth` içinden gelir). `webSdk`, oyunun web SDK'sını kullanıp kullanmadığını söyler (tarayıcı seçeneklerini etkiler). Durum (state) ve yan etki yoktur. `page.tsx` tarafından çağrılır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/plugin-list.tsx` — liste, istatistikler, loglar ve "New plugin" penceresi

Bir client component'tir. Tüm veriyi React state içinde tutar ve düzenli aralıklarla sorgulayarak (polling) yeniler.

#### `Plugin`, `Log`, `Runs` tipleri
`Plugin`: `id`, `name`, `enabled`, `liveVersion` (sayı ya da null), `updatedAt` (ISO metni), `ownSettings` (plugin'in kendi bağlantı ayarları varsa true), `handlers` (`{kind, name}` listesi). `Log`: `plugin` (ad), `failed`, `message`, `at`. `Runs`: `runs`, `errors`, `micros` (toplam çalışma süresi, mikrosaniye cinsinden; yani ortalama = micros / runs).

#### `refreshMs` = 10000
Verinin milisaniye cinsinden ne sıklıkla yeniden yüklendiği.

#### `kinds`
İşleyici türünü kolay bir kelimeye eşler: `rpc` için "call", `hook` için "event", `job` için "timer". Bilinmeyen bir tür hiçbir şey göstermez (undefined).

#### `stateOf(plugin)`
Saf (pure) yardımcı. `{label, tone}` döndürür: `liveVersion` null ise "Draft" (düz etiket); aksi halde açıksa "Live vN" (yeşil "public" etiketi), kapalıysa "Off" ("server" etiket stili). Her kart için kullanılır.

#### `PluginList({ gameId })`
Bileşenin kendisi. State: `plugins` (null = hâlâ yükleniyor), `logs`, `runs`, `onlyErrors` (log filtresi), `failed` (yükleme hatası), `name` (yeni plugin adı), `pending`, `problem` (pencere hata metni). `modal` adlı bir ref, `<dialog>` öğesine işaret eder.

Türetilen değerler: `shownLogs` (tüm loglar ya da yalnızca başarısız olanlar), `live` (canlı sürümü olan ve açık plugin sayısı), `average` (çalıştırma başına milisaniye; hiç çalıştırma yoksa 0).

`gameId` üzerindeki effect: bir `AbortController` oluşturur, `load` fonksiyonunu tanımlar; `load`, `/api/game/plugins?id=<gameId>` ve `/api/game/usage?id=<gameId>` adreslerini `Promise.all` ile aynı anda çeker. İkisinden biri ok değilse hata fırlatır. Başarıda `plugins`, `logs` ve `usage.plugins` değerini (kullanım cevabının `plugins` kısmı) saklar ve `failed`'i temizler. `AbortError` olmayan bir hatada `failed`'i ayarlar (önceki iyi liste ekranda kalır). `load`'u hemen çalıştırır, sonra `setInterval` ile her `refreshMs` sürede bir çalıştırır. Temizlik (cleanup) zamanlayıcıyı siler ve süren istekleri iptal eder; böylece sayfadan çıkmak ya da oyunu değiştirmek ortada kalmış istek bırakmaz.

`start()`: `problem`'ı temizler ve `showModal()` ile pencereyi açar. İki "+ New plugin" düğmesi de bunu kullanır.

`create(event)`: form gönderme (submit) işleyicisi. Normal gönderimi durdurur, `pending`'i ayarlar, `/api/game/plugins/create` adresine `{gameId, name: name.trim(), source: pluginStarter(name.trim())}` ile POST yapar. `pluginStarter` (`@/lib/starter-code` içinden), o adla bir `ansekai.rpc` kaydeden, çağıranı loglayan ve `{ ok = true }` döndüren küçük bir Luau örneği verir. Başarıda (cevap ok ve bir `id` var) önce pencereyi kapatır (yorum, açık bir modal'ın bir sonraki sayfayı engellemeye devam edeceğini söyler), adı temizler, pending'i temizler ve yeni plugin'in editörüne `router.push` yapar. Başarısızlıkta hata kodunu bir mesaja eşler: `name_taken` ("A plugin has this name already."), `invalid_name` ("Names use letters, digits and _ - . : only."), `too_many_plugins` ("A game can have 50 plugins."), diğer her şey için genel bir mesaj. Ağ hatası da genel mesajı verir. 50 sınırı ve ad kuralı metinlerde yazılıdır; gerçek denetimler sunucudadır (bu dosyada değil).

Çizim sırasıyla: dört kutulu bir istatistik satırı (Live plugins `live / total` olarak, Runs this month, Errors, Average run ms cinsinden 2 ondalıkla; kullanım yüklenmediyse çalıştırma ve hata için "–", ama bu durumda ortalama "0.00 ms" gösterir; sayılar `toLocaleString("en-US")` ile biçimlendirilir); `failed` ise bir hata satırı; liste boşken "+ New plugin" düğmeli bir "No plugins yet" kartı; plugin'ler varsa bir plugin kartları ızgarası. Her kart, editöre giden bir `Link`'tir (`data-iris="off"` sitenin işaretçi efektini kapatır) ve şunları içerir: renkli bir harf işareti (`@/lib/format` içindeki `toneOf(name)` addan bir renk verir), ad, `ownSettings` ise bir "Own settings" etiketi, durum etiketi, en fazla 5 işleyici çipi (`tür kelimesi` + ad), geri kalanlar için bir "+N" çipi, işleyici yoksa "Not published yet" ve "Updated <timeAgo>". Izgaranın son öğesi bir "+ New plugin" kart düğmesidir. Sonra All/Errors geçiş düğmeli (`aria-pressed`) Logs konsolu gelir; ya bir boş mesaj ("No errors, nice." ya da "Errors and ansekai.log lines show up here." - `ansekai.log`, plugin'lerin log yazmak için kullandığı Luau fonksiyonudur) ya da satır listesi (saat, plugin adı, mesaj; başarısız satırlar failed stilini alır; satırların id'si olmadığı için `key` indekstir). Son olarak, ad girişi (maxLength 64, required), problem metni, Cancel ve Create düğmeleri olan `<dialog>` gelir.

Sınır durumlar: loglar yalnızca liste ile birlikte yenilenir, bu yüzden 10 saniyeye kadar eski olabilir. İşleyici çiplerinin key'i `kind+name`'dir; aynı tür ve ada sahip iki işleyici çakışır. `Plugin`/`Log` nesneleri sunucudan denetlenmeden gelir (yalnızca tip dönüşümü yapılır).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/page.tsx` — editörün sunucu sayfası

#### `metadata`
Başlık "Plugin · Ansekai".

#### `Editor({ params })` (özel)
`gameId` ve `pluginId` için `params`'ı bekler ve `<PluginEditor key={pluginId} .../>` döndürür. `key`, bir plugin'den ötekine geçerken React'in editörün tüm state'ini atmasını sağlar.

#### `PluginPage({ params })` (varsayılan export)
`Editor`'ı null fallback'li `Suspense` içine sarar. Not: liste sayfasından farklı olarak burada `getGame` denetimi yapmaz; plugin isteği başarısız olunca editörün kendisi listeye çıkar.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/plugin-editor.tsx` — editör ekranının tamamı

Client component. Yerleşim: solda üst çubuğu ve kod alanı olan konsol tarzı bir kart (`../../script-area` içindeki `ScriptArea`; içinde ya bir metin editörü ya da Kumi görsel grafik editörü bulunur); sağda bir yan sütun.

#### `Handler`, `Plugin`, `Player`, `TestResult` tipleri
`Handler`: `kind`, `name`, `public` (istemciler "server only" bir fonksiyon olmadan onu çağırabilir), `everySeconds` (job'lar için). `Plugin`: `name`, `enabled`, `liveVersion`, `source` (Luau metni), `graph` (Kumi grafiği; elle yazılan kod için null; Kumi, Ansekai'nin Luau'ya derlenen görsel betik sistemidir), `handlers`, `versions` (`{version, createdAt}`), `ownSettings`, `settings` (kendisinin ya da Plugins modülünün), `webSdk`. `Player`: `id`, `email`. `TestResult`: `outcome`, `value`, `code`, `error`, `logs`, `micros`.

#### `outcomes`
Test sonuçlarının metinleri: done "Finished", failed "Stopped with ansekai.fail", crashed "Crashed", timeout "Ran out of time", memory "Ran out of memory". Bilinmeyen bir sonuç hiçbir şey yazdırmaz.

#### `kinds`
Listedekiyle aynı eşleme: rpc "call", hook "event", job "timer".

#### `every(seconds)`
Bir timer için metin: tam saatler "every N h" verir; aksi halde yuvarlanmış dakikalarla "every M min". 30 saniyelik bir job "every 1 min" (yuvarlama) gösterir, 20 saniye "every 0 min" gösterir. (Sunucunun bu tür değerlere izin verip vermediği bu dosyada yok.)

#### `nameOfError(error)`
`rpc_taken` için "Another plugin of this game has an rpc with the same name." döndürür, diğer durumlarda "Couldn't do that. Try again."

#### `PluginEditor({ gameId, pluginId })`
State: `plugin` (yüklenene dek null), `start` (editörün başladığı kaynak; yüklenene dek null), `notice` (yeşil durum metni), `problem` (kırmızı hata metni, ayrıca `ScriptArea`'ya `error` olarak geçirilir), `pending` (bir istek çalışıyor; düğmeleri devre dışı bırakır), `changed` (kaydedilmemiş düzenlemeler), `asking` (silme onayı açık), test girdileri `rpcName`, `playerId`, `params` (varsayılan `"{}"`), `result`, `players`. Editör içeriği için ref/state: `text` (ref, güncel kaynak metni), `drawn` (ref, güncel Kumi grafiği), `startGraph`, `drawing` (plugin grafik olarak çizildiğinde true; konsolu açık renkli yapar).

`text` ve `drawn` için neden ref: editör her tuş vuruşunda değişir; ref'ler her biri için tüm ekranı yeniden çizmeyi önler. Çizimi tetikleyen `setChanged(true)`'dur.

İç fonksiyonlar kaynak sırasıyla:

- `post(path, body)` (`gameId`, `pluginId` üzerinde useCallback): `/api/game/plugins/<path>` adresine `{gameId, pluginId, ...body}` ile JSON POST yapar. `{response, answer}` döndürür; `answer` ayrıştırılmış JSON ya da null'dur (ayrıştırma hatası yutulur). Save, publish, rollback, toggle, remove tarafından kullanılır.
- `load()` (useCallback): `/api/game/plugin?id&pluginId` adresine GET yapar. Ok değilse: listeye `router.replace` yapar, null döndürür. Ok ise: `plugin`'i ayarlar ve onu döndürür. Editör metnini SIFIRLAMAZ; yani yayımlamadan sonra yeniden yükleme taslağınızı editörde tutar.
- İlk `useEffect`: bir `AbortController` ile ilk yükleme. Ok değilse: listeye geri döner. Ok ise: `source`'u `text.current` içine koyar, grafiği `readGraph` ile okur (`@/lib/kumi/graph` içinden; bir `Graph` ya da bozuk/eksik veri için null döndürür), `drawing`, `startGraph`, `plugin`, `start`'ı ayarlar. İkinci fetch `/api/game/players?id` adresini yükler ve seçicinin okunabilir bir ad göstermesi için her birini `{...player, email: playerName(player)}` olarak eşler. Hatalar yok sayılır. Cleanup ikisini de iptal eder.
- `save()` (useCallback): `post("save", {source: text.current, graph: drawn.current})`; ok ise `changed`'ı temizler; işe yarayıp yaramadığını döndürür.
- `act(work)`: tüm düğmelerin kullandığı sarmalayıcı. `pending`'i ayarlar, `problem` ve `notice`'i temizler, `work`'ü çalıştırır ve bir hata fırlatılırsa "Can't reach the server. Check your connection." gösterir; sonra `pending`'i temizler. Not: düz bir fonksiyondur (her çizimde yeniden oluşur), yine de `saveNow` bağımlılık olarak yalnızca `save`'i listeler; `act` yalnızca setter'ları kullandığı için bu çalışır.
- `saveNow()` (useCallback): save'i `act` içinde çalıştırır; başarıda "Saved." gösterir (başarısızlıkta hiçbir şey göstermez, hata metni de yoktur). Ayrıca `ScriptArea`'ya `onSave` olarak geçirilir (kaydetmek için editör kısayolu).
- `publish()`: `act` içinde önce `save()` (sonucu denetlenmez, kayıt başarısız olsa bile yayımlama sürer), sonra `post("publish")`. Ok ise: "Published, clients run this code now." bildirimi ve `load()`. Ok değilse: hata `code_error` ise sunucunun `message`'ını gösterir (bir Luau derleme hatası metni), aksi halde `nameOfError`.
- `rollback(version)`: sürümle birlikte `rollback` POST'u. Ok ise: "Version N is live again, your draft stayed in the editor." bildirimi ve yeniden yükleme; hatalar publish'teki gibi. Rollback editördeki metne dokunmaz.
- `toggle()`: `enabled: !plugin?.enabled` ile `enable` POST'u; ok ise yeniden yükler. Başarısızlık hiçbir şey göstermez.
- `remove()`: onayı kapatır, `delete` POST'u; ok ise listeye `router.push`. Başarısızlık hiçbir şey göstermez.
- `test()`: `params`'ı JSON olarak ayrıştırır (geçersizse: "The params aren't valid JSON." problemi ve durur). `/api/game/plugins/test` adresine `{gameId, pluginId, source: text.current, name: rpcName.trim(), playerId: playerId.trim(), params}` ile POST yapar (buradaki `params` metin değil, ayrıştırılmış JSON değeridir). Editör metnini gönderdiğine dikkat: kaydetmeden ya da yayımlamadan test edebilirsiniz. "Try it" metni, gerçek veri üzerinde çalıştığını ve sonra her değişikliği geri aldığını söyler (geri alma sunucu tarafından yapılır; burada denetlenmedi). Ok ise: sonucu saklar. `code_error`: mesajı gösterir. `player_not_found`: "This game has no player with that id." Diğer durumlarda `nameOfError`.

Veri gelmeden önce (`!plugin || start === null`) null döndürür. Sonrasında: `rpcs` (türü rpc olan işleyiciler, bir `<datalist>` içinde ad önermek için kullanılır) ve `on` (canlı ve açık).

Çizim, solda: bir geri bağlantısı ("Plugins"), bir nokta (`on` ise live stili), `<name>.luau` dosya adı, bildirimi ya da "Not saved yet" yazısını gösteren bir durum `<small role="status">`, bir durum etiketi, "Save draft" ve "Publish" düğmeleri olan bir çubuk. Sonra `start`, `graph={startGraph}`, `kind="plugin"`, `error={problem}` ve `onChange(value, graph)` ile `ScriptArea`; `onChange` ikisini de ref'lere yazar, `drawing`'i günceller ve `changed`'ı ayarlar. Altında `problem`'ı tekrarlayan `codeError` satırı bulunur.

Sağ sütun (`aside`; `data-lenis-prevent`, sitenin yumuşak kaydırma kütüphanesinin fare tekerleğini almasını durdurur): "Try it" kartı (öneri listeli Function girişi, "No player" ve oyuncuları içeren bir Player `Select`, JSON olarak Params, pending iken ya da fonksiyon adı boşken devre dışı bir Run düğmesi ve sonuç kutusu; sonuç kutusu sonuç metnini, isteğe bağlı `: code`'u, ms cinsinden süreyi, "test run, nothing was saved" yazısını, `done` ise döndürülen değeri JSON olarak, `error` metnini ve `logs`'u gösterir); "What it offers" kartı (her işleyici adı, küçük metinle: job'lar için timer metni, aksi halde `public ` öneki artı tür kelimesi; boşken "Publish to see what clients can call."); `OwnSettings`; "Versions" kartı (her sürüm yaşıyla; canlı olan "Live" etiketi alır, diğerleri "Go back" düğmesi alır; boşken "Every publish is kept here."); ve "Turn off"/"Turn on" (yalnızca canlı sürüm varsa) ile "Delete" içeren son bir kart; "Delete", rpc'lerin, hook'ların ve timer'ların hemen durduğunu, kodun ve tüm sürümlerin kalıcı olarak gittiğini söyleyen bir `ConfirmDialog` açar.

Çağıranlar: yalnızca `[pluginId]/page.tsx`.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/plugins/[pluginId]/own-settings.tsx` — "Own settings" kartı

Client component. Varsayılan olarak bir plugin, Plugins modülünün ayarlarını izler (bağlantı modu, güvenlik, hız sınırı, erişim). Bu kart, tek bir plugin'e kendi kopyasını vermenizi sağlar.

#### `OwnSettingsProps`
`gameId`, `pluginId`, `own` (güncel anahtar), `settings` (bir `ModuleConfig`), `webSdk`.

#### `OwnSettings({ gameId, pluginId, own, settings, webSdk })`
State, başlangıçta prop'ları kopyalar: `own`, `settings`, `pending`, `failed`. `change(next)`, `/api/game/plugins/settings` adresine `{gameId, pluginId, own: next}` ile POST yapar. Ok değilse: hata fırlatır ve `failed`'i ayarlar. Ok ise: `settings`'i `response.settings` ile değiştirir (sunucu şu an geçerli ayarları gönderir; açıldığında modülünkinin kopyası olarak başlarlar) ve `own`'u ayarlar. Anahtar, `aria-checked` taşıyan bir `role="switch"` düğmesidir ve pending iken devre dışıdır.

`own` true iken bir ipucu gösterir ("They started as a copy of the module. Clients move this plugin to its connection by themselves.") ve `module={"plugin:" + pluginId}` ile bir `ModuleSettings` gösterir. Onun `key={JSON.stringify(settings)}` değeri, ayarlar her değiştiğinde yeni bir mount'a zorlar; böylece iç state yeni değerlerle yeniden başlar (kod yorumu bunun her anahtar değişiminden sonra temiz bir başlangıç olduğunu söyler). False iken açmayı öneren bir ipucu gösterir. Başarısızlık "Couldn't change that. Try again." gösterir.

Sınır durum: iyimser (optimistic) state kullanılmaz; anahtar yalnızca sunucu cevap verdikten sonra hareket eder. Çağıranlar: `plugin-editor.tsx`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `refreshMs` (plugin-list.tsx) | 10000 | Liste, loglar ve kullanım her 10 saniyede yeniden yüklenir. |
| Plugin üst sınırı | oyun başına 50 | Yalnızca `too_many_plugins` metninde geçer; sınırı sunucu uygular. |
| Ad girişi `maxLength` | 64 | Plugin adı için tarayıcı tarafı sınırı. |
| Ad kuralı metni | harfler, rakamlar, `_ - . :` | `invalid_name` mesajı; kuralı sunucu uygular. |
| Gösterilen işleyici çipleri | 5 | Geri kalanlar bir "+N" çipi olur. |
| `kinds` | rpc=call, hook=event, job=timer | Kolay işleyici kelimeleri (hem listede hem editörde). |
| `outcomes` | done, failed, crashed, timeout, memory | Test sonucu metinleri. |
| Varsayılan `params` | `"{}"` | Başlangıç test parametreleri. |
| Liste sayfası için modül adı | `"plugins"` | `ModuleSettings`'e geçirilir. |
| Tek bir plugin için modül adı | `"plugin:<pluginId>"` | `OwnSettings` içinde `ModuleSettings`'e geçirilir. |
| Kullanılan route'lar (GET) | `/api/game/plugins`, `/api/game/usage`, `/api/game/plugin`, `/api/game/players` | Veri okur. |
| Kullanılan route'lar (POST) | `/api/game/plugins/create`, `save`, `publish`, `rollback`, `enable`, `delete`, `test`, `settings` | Veri değiştirir. |
| Ele alınan hata kodları | `name_taken`, `invalid_name`, `too_many_plugins`, `rpc_taken`, `code_error`, `player_not_found` | Metinlere eşlenir. |

## Dikkat edilecek tuzaklar

- Yayımlama, öncesindeki kayıt başarısız olsa bile durmaz; sunucuda ne varsa onu yayımlar. Bildirime bakın.
- Save, toggle ve delete başarısızlıkta hata metni göstermez (yalnızca `act` içindeki ağ hatası metni vardır). Reddedilen bir istek, hiçbir şey olmamış gibi görünür.
- Test çalıştırması her şeyi geri alır, bu yüzden `ansekai.mail.send` orada hiçbir e-postayı sıraya koymaz. Yine de cevap verir: e-posta gidemeyecekse false, bir neden ve kayıtlarda bir satır, örneğin `unknown_template` ya da `not_verified`. Olmayan bir dilde hiç gönderilmeyen bir şablon `no_language` cevabını verir, bunun kayıtlara yazılıp yazılmayacağını şablonun ayarları söyler. E-postanın kendisini görmek için [Mail sayfasında](../frontend-dashboard-game-mail/README.md) şablonun düzenleyicisindeki "Send it to me" düğmesini kullanın.
- Rollback ve publish, plugin'i `load()` ile yeniden yükler; `load()` bilerek editör metnini değiştirmez. Editördeki taslak canlı sürümden farklı olabilir.
- `text` ve `drawn` ref'tir: tek başlarına değiştirmek yeniden çizmez. Her zaman `setChanged(true)` çağırın (`onChange` içinde yapılır).
- `PluginEditor`, `page.tsx` içinde `key={pluginId}` değerini korumalıdır; yoksa önceki plugin'in state'i sonrakine sızar.
- `router.push`'tan önce "New plugin" penceresini kapatın; aksi halde modal bir sonraki sayfanın üstünde açık kalır.
- `OwnSettings`, `ModuleSettings` üzerinde `key={JSON.stringify(settings)}` değerine ihtiyaç duyar; onsuz iç form, anahtardan sonra eski değerleri tutar.
- Server component'ler client component'lere yalnızca veri geçirir; fonksiyon geçirmeyin (`PluginSettings` bu yüzden vardır).
- `ownSettings` etiketi ve "own"un sunucu tarafındaki anlamı backend'dedir (belirsiz: bu klasörde değil).

## Nasıl değiştirilir

1. Create için yeni bir hata mesajı ekleme: `plugin-list.tsx` içinde, `create` fonksiyonunda `setProblem(...)` zincirini yeni `body.error` koduyla genişletin. Aynı kodu sunucuya da ekleyin.
2. Yeni bir işleyici türü ekleme (örneğin call/event/timer dışında yeni bir kelime): hem `plugin-list.tsx` hem `plugin-editor.tsx` içindeki `kinds`'a ekleyin ve özel bir ifade gerekiyorsa "What it offers" altındaki metni güncelleyin (job'ların `every` kullanması gibi).
3. Editöre yeni bir eylem düğmesi ekleme (örneğin "Duplicate"): `plugin-editor.tsx` içine `act(async () => { ... post("duplicate", {...}) ... })` çağıran bir fonksiyon ekleyin, son yan karta bir düğme ekleyin ve sunucuya karşılık gelen `/api/game/plugins/duplicate` route'unu ekleyin.
4. Yeni bir test sonucu ekleme: kodunu ve metnini `plugin-editor.tsx` içindeki `outcomes`'a ekleyin.
5. Listenin yenileme hızını değiştirme: `plugin-list.tsx` içindeki `refreshMs`'i değiştirin.
