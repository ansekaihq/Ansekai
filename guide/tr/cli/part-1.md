# cli — bölüm 1: `ansekai` komut satırı aracı (bin, src, test)

## Bu bölüm nedir

Ansekai, bu projenin oyun arka ucu (backend) platformudur. Ansekai üzerindeki bir oyunun sunucu kodu Luau (küçük ve hızlı bir betik dili) ile yazılır. Bu kod üç türdür: **plugin**'ler (bir şey olduğunda çalışan kod, örneğin bir oyuncu çağrısı), **room template**'ler (bir odanın kodu ve ayarları; oda, canlı bir maç alanıdır; bu araçta "rooms") ve **loop**'lar (bir tick hızıyla tekrar tekrar çalışan kod, bir zamanlayıcı gibi). Bu kod normalde web panelinde (Ansekai'nin yönetim sitesi) düzenlenir. Panel ayrıca aynı mantığın **Kumi** ile çizilmesine de izin verir; Kumi, Ansekai'nin görsel (graf) betik sistemidir.

`ansekai` CLI'ı (klasör `Ansekai/SDKs/cli`, npm paketi `ansekai`, sürüm 1.0.0, MIT, Node 20 veya üstü, bağımlılık yok), bir git deposundaki Luau dosyalarıyla oyunda saklanan kodu birbirine eşit tutar. Deponuzda `.luau` dosyaları yazılır, `ansekai push` çalıştırılır ve oyun kodu alır. `ansekai pull` bunun tersini yapar. `status` farkları gösterir. Aracın giriş bilgisi bir **deploy key**'dir (panelde oyunun Settings sayfasında üretilen, `read`, `write`, `publish` kapsamlarına (scope) sahip bir gizli anahtar). **Scope**, bir anahtarın tek bir iznidir.

Altı küçük kaynak dosyası ve bir test vardır: `bin/ansekai.mjs` aracı başlatır, `src/cli.mjs` tüm komutları barındırır, `src/api.mjs` HTTP istemcisidir, `src/config.mjs` `ansekai.json` dosyasını okur ve denetler, `src/files.mjs` deponun içinde okur ve yazar, `src/sites.mjs` bir kişinin adını verdiği siteleri hatırlar, `src/kinds.mjs` üç türü ve URL'lerini tanımlar. `test/cli.test.mjs` tüm CLI'ı bellekteki sahte bir panel sunucusuna karşı çalıştırır.

## Baştan sona nasıl çalışır

```
bin/ansekai.mjs
   main(argv, {env, cwd, out, err, confirm}) (src/cli.mjs)
      parse(argv) -> {command, flags, names}
      command -> init | status | push | pull | whoami
          readConfig(cwd) + entriesOf(config)     (src/config.mjs)  what the repo says
          connect(): key from env, siteFor(), GET /api/deploy/whoami, game check
          needs(): scope check
          remoteOf()/detailOf() via Api             (src/api.mjs, kinds.mjs)  what the game has
          compare local file vs remote source
          push: POST create / save / publish    pull: write files
      return exit code (0 ok, 1 problem, 2 no command)
```

Bir push örneği: `ansekai.json` şunu söyler: `{"plugins": {"profile": "server/profile.luau"}}`. `push` dosyayı okur, oyundan plugin listesini ister, `profile`'ı bulur, detayını yükler, kaynağın farklı olduğunu görür, "save" planlar, sonra `/api/game/plugins/save` adresine POST eder. `--publish` ile bunun ardından `/api/game/plugins/publish` adresine POST eder; böylece kaydedilen kod canlı olur. İlk değişiklik gönderilmeden önce her şey denetlenir (tüm dosyalar var mı, hiçbir Kumi grafı kaybolmayacak mı).

Anahtar yalnızca `ANSEKAI_DEPLOY_KEY` ortam değişkeninden gelir, hiçbir zaman depodaki bir dosyadan gelmez. Site adresi `--url`, `ANSEKAI_URL` veya `ansekai.json` içindeki `url` alanından gelir; güvenlik kuralları vardır ("Things that bite" bölümüne bakın).

## Dosyalar

### `bin/ansekai.mjs` — çalıştırılabilir giriş noktası

`node` shebang'li kısa bir betiktir (`package.json`'daki `bin` budur). `main`'i `../src/cli.mjs` içinden içe aktarır ve `process.exitCode` değerini `main`'in döndürdüğü değere ayarlar; ona `process.argv.slice(2)` ve bir `io` nesnesi verir: `env` (process.env), `cwd`, `out` (stdout), `err` (stderr), `confirm`. `process.exit` yerine `exitCode` kullanmak bekleyen çıktının boşaltılmasını (flush) sağlar. Üst düzey (top-level) `await` kullanır. Not: `io.fetch` burada geçirilmez, bu yüzden `Api` `globalThis.fetch`'e geri döner.

#### `confirm(question)`
stderr'e bir evet/hayır sorusu yazar ve cevabı stdin'den okur; `y` ya da `yes` için true. İkisinde de terminal yoksa hemen false'tur: bir betiğe soru sorulmaz ve evet sayılmaz.

### `src/api.mjs` — deploy key'li HTTP istemcisi

Her çağrı `Authorization: Bearer <key>` taşır ve her cevap JSON'dur.

#### `class ApiError extends Error`
Başarısız bir çağrı için hata. Yapıcı `(status, code, body)`; mesaj `code`'dur. Alanlar: `status` (HTTP durumu, ağ başarısız olduysa `0`), `code` (`unreachable`, `not_json` gibi kısa bir kelime, sunucunun `error` alanı veya `status_<n>`), `body` (ayrıştırılmış JSON cevabı veya küçük bir nesne). `Api.call` tarafından fırlatılır; `main`'de, `connect`'te (401 için) ve `push` döngüsünde yakalanır. `.body`'yi kim kullanır: `explain`, `body.message`'ı okur.

#### `class Api`
Yapıcı `(url, key, fetchImpl = globalThis.fetch)`. `url`'nin sondaki eğik çizgilerini keser. `fetchImpl` değiştirilebilir (CLI `io.fetch` geçirir; bu normal çalıştırmalarda tanımsızdır, yani varsayılan geçerli olur; testler gerçek fetch'e ve gerçek bir yerel HTTP sunucusuna dayanır).

#### `Api.call(method, path, body)`
İsteği `url + path` adresine gönderir. `Content-Type: application/json` ve bir JSON gövdesini yalnızca `body` verildiğinde ekler (yani yanlış değerli (falsy) bir body, gövde yok demektir). Adımlar ve hatalar:
- ağ hatası (`fetch` fırlatır) `ApiError(0, "unreachable", {message})` olur; message değeri `error.cause?.message ?? error.message`'dır;
- cevap metni okunur; boş metin `{}` demektir; JSON olmayan metin `ApiError(status, "not_json", {text: first 200 chars})` olur;
- 2xx olmayan bir durum `ApiError(status, answer.error ?? "status_<n>", answer)` olur;
- aksi halde ayrıştırılmış cevap döndürülür.
Yan etki: yalnızca ağ. Yeniden deneme yok, zaman aşımı (timeout) yok (belirsiz: hiç zaman aşımı ayarlanmamış; takılan bir sunucu CLI'ı da takılı bırakır).

#### `Api.get(path)` ve `Api.post(path, body)`
`call("GET", path)` ve `call("POST", path, body)` için kısayollar.

### `src/kinds.mjs` — üç sunucu kodu türü ve rotaları

Panel aynı şeyleri her tür için biraz farklı adlandırır (örneğin room template listesi `rooms` yerine `templates` ile cevap verir). Bu dosya bunu gizleyen tek tablodur; bu yüzden `cli.mjs` içinde türe göre dallanma yoktur.

#### `kinds` (dışa aktarılan sabit)
`plugins`, `rooms`, `loops` anahtarlı bir nesne. Her türün şunları vardır:
- `label`: mesajlarda kullanılan kelime (`plugin`, `room template`, `loop`).
- `list(game)`: liste çağrısının URL yolu.
- `listed(answer)`: liste cevabından diziyi seçer.
- `detail(game, id)`: tek bir öğenin URL yolu.
- `detailed(answer)`: detay cevabından öğeyi seçer.
- `idField`: POST gövdelerindeki id'nin adı (`pluginId`, `templateId`, `loopId`).
- `create`, `save`, `publish`: POST yolları.
- `settings`: bir `ansekai.json` girdisinin bu tür için sahip olabileceği ek anahtarlar.
- `createOnly`: yalnızca yeni öğe yapılırken kullanılan ayarlar; bir save canlı değeri korur.

Somut değerler aşağıdaki tablodadır. Plugin'lerin ayarı yoktur ("bir plugin'in ayarları modülündedir, panel onları değiştirir"; modül, bir oyunun özellikleri gruplayan birimidir). Loop'lar `tickRate`'e izin verir, ancak bu `createOnly`'dir, çünkü çalışan bir loop'un hızı panelde değiştirilir.

#### `kindNames` (dışa aktarılan sabit)
`Object.keys(kinds)`, yani bu sırayla `["plugins", "rooms", "loops"]`. Sıra, `status`, `push`, `pull` çıktısının sırasını belirler.

### `src/config.mjs` — `ansekai.json` dosyasını okuma ve denetleme

`ansekai.json` (çalışma dizininde) şuna benzer:
```
{ "url": "https://...", "game": "<game id>",
  "plugins": { "profile": "server/plugins/profile.luau" },
  "rooms":   { "arena": { "file": "server/rooms/arena.luau", "maxPlayers": 8 } },
  "loops":   { "spawner": { "file": "server/loops/spawner.luau", "tickRate": 10 } } }
```
Bir girdi ya bir yol metnidir ya da `file` artı türünün ayarlarını taşıyan bir nesnedir.

#### `configName` (sabit)
`"ansekai.json"`.

#### `class ConfigError extends Error`
Yapılandırma dosyasıyla ilgili, bir cümle olarak anlatılan bir sorun. `main` mesajını yazdırır ve 1 döndürür.

#### `insideRepository(file)`
Yalnızca `file` depo içinde kalan göreli bir yolsa true döndürür. Şu durumlarda false: POSIX veya Windows'ta mutlak yol (`win32.isAbsolute`, yani `C:\...` Linux'ta da yakalanır), NUL karakteri içeriyor, veya `normalize` sonrası `..`'e eşit ya da `../` veya `..\` ile başlıyor. Neden: herkes `ansekai.json` dosyasını düzenleyen bir pull request açabilir; `../../.ssh/id_ed25519` gibi bir yol, push'un oyuna bir sır göndermesine ve pull'un onun üzerine yazmasına yol açardı. `entriesOf` tarafından çağrılır. Sınır: yalnızca metin denetimidir; bağlantılar (symlink) daha sonra `src/files.mjs` ile ele alınır.

#### `readConfig(cwd)`
`cwd/ansekai.json` dosyasını okur ve ayrıştırır. Dosya okunamazsa ("No ansekai.json here. Run "ansekai init"..."), JSON değilse veya düz bir nesne değilse (diziler ve null reddedilir) `ConfigError` fırlatır. Nesneyi döndürür. `status`, `push`, `pull`, `init`, `whoami` tarafından çağrılır (`whoami`'de bir hata `.catch` ile `null`'a çevrilir).

#### `entriesOf(config)`
Yapılandırmayı, `kindNames` sırasında `{kind, name, file, settings}` öğelerinden oluşan tek düz bir listeye çevirir. Her tür için: grup (eksikse `{}`) bir nesne olmalı, dizi olmamalı. Her değer bir metin (`{file}` olur) veya bir nesnedir; boş olmayan bir metin `file`'ı gerekir; dosya `insideRepository` denetiminden geçmelidir; diğer her anahtar `kinds[kind].settings` içinde olmalıdır, aksi halde `a plugin takes none` gibi bir `ConfigError` fırlatılır. Ayar değerleri denetlenmeden kopyalanır (tür veya aralık denetimi yok; sunucu karar verir). Dosyalara veya ağa dokunmaz.

Sınır durumlar: metin veya sayı olan bir grup `ConfigError` fırlatır. `null` olan bir grup boş okunur, çünkü `config[kind] ?? {}` `null`'ı da değiştirir. Değeri `null` olan veya dosyası olmayan bir girdi "needs a file" hatası fırlatır.

#### `writeConfig(cwd, config)`
Nesneyi 2 boşluklu ve sonda yeni satırlı JSON olarak, `writeInside` ile `cwd/ansekai.json` dosyasına yazar. `init` ve `pull --all` tarafından çağrılır. Sormadan üzerine yazar.

### `src/files.mjs` — deponun içinde okuma ve yazma

Bir pull request herhangi bir yol ve herhangi bir bağlantı getirebilir, bu yüzden CLI okuyacağı ve yazacağı yere önce bakar.

#### `class FileError extends Error`
Gitmemesi gereken bir yere giden bir yol, bir cümleyle anlatılır. `main` mesajını yazdırır ve 1 döndürür.

#### `placeOf(cwd, file)`
Özel. Deponun bir yolunun gerçekte nerede olduğunu, orada henüz bir şey yoksa `null` döndürür. Yolu parça parça `lstat` ile yürür: bir bağlantı `realpath` ile izlenir, hiçbir yere gitmeyen bir bağlantı `FileError("<file> goes through a link that leads nowhere")` fırlatır ve yoldaki her yer `cwd` içinde olmalıdır, değilse `FileError("<file> leads outside of the repository")`. Hiçbir yere gitmeyen bağlantı neden reddedilir: eksik bir dosya gibi görünür, ama içinden yazmak ucunda bir dosya oluştururdu.

#### `readInside(cwd, file)`
Dosyanın metni, dosya yoksa `null`. `readLocal` kullanır.

#### `writeInside(cwd, file, text)`
`placeOf`'un bulduğu yere yazar. Orada bir şey yoksa eksik klasörleri, sonra hiçbir bağlantıyı izlemeyen `wx` bayrağıyla yeni bir dosya oluşturur. `pull` ve `writeConfig` kullanır.

### `src/sites.mjs` — bir kişinin adını verdiği siteler

`ansekai.json` depoyla birlikte gelir, bu yüzden anahtarın nereye gideceğine tek başına onun `url` alanı karar vermez. Birinin `--url` ya da `ANSEKAI_URL` ile adını verdiği ya da evet dediği siteler o kişinin bir dosyasında durur: `$XDG_CONFIG_HOME/ansekai/sites.json`, Windows'ta `%APPDATA%` içinde, yoksa `~/.config/ansekai/sites.json`. İçinde `{"sites": ["https://ansekai.dev"]}` vardır, anahtar yoktur.

#### `knowsSite(env, origin)`
Origin dosyada var mı. Eksik ya da bozuk bir dosyada site yoktur.

#### `rememberSite(env, origin)`
Origin'i dosyaya ekler. Yazılamayan bir ev klasörü hata değildir, o zaman sitenin adı yeniden verilmelidir.

### `src/cli.mjs` — ayrıştırma, güvenlik denetimleri ve beş komut

#### `usage` (sabit)
Yardım metni: `init`, `status`, `push [names]` (`--publish`, `--dry-run`, `--replace-graph`), `pull [names]` (`--all`, `--force`), `whoami` komutları, `--url <site>` seçeneği ve anahtarın `ANSEKAI_DEPLOY_KEY`'den geldiği notu.

#### `class Stop extends Error`
Özel (private). "Bir cümle olarak anlatılan sorun, yığın izi (stack) yok". Beklenen her başarısızlık için fırlatılır; `main` onu yazdırır ve 1 döndürür.

#### `parse(argv)`
Argüman listesini alır. İlk öğe her zaman komuttur (bayrağa benziyor olsa bile); gerisi taranır. Bayraklar: `--publish`, `--dry-run`, `--replace-graph`, `--force`, `--all`, `--url <value>` (sonraki argümanı alır; yoksa `url` `undefined` olur), `--help`/`-h`. `--` ile başlayan başka her kelime `Stop("Unknown option ...")` ve usage fırlatır. Geri kalan her şey bir `name`'dir (komutu sınırlamak için bir girdi adı). Not: `-h` dışındaki tek tireli bir kelime name sayılır. `{command, flags, names}` döndürür. Bayraklar, anlamsız oldukları komutlarda bile her komut için kabul edilir.

#### `same(first, second)`
İki metni `\r\n`'yi `\n`'ye çevirdikten sonra karşılaştırır. Neden: Windows satır sonları bir dosyayı değişmiş gibi göstermemelidir.


#### `readLocal(cwd, file)`
Dosya metnini `\r\n`'leri `\n`'ye çevrilmiş olarak döndürür; dosya yoksa `null` döndürür (`readInside`). `status`, `push`, `pull` tarafından kullanılır.

#### `isLocal(url)`
Bir url'nin sunucusu bu makine mi: `localhost`, `127.0.0.1` ya da `[::1]`.

#### `siteFor(io, flags, config)`
Anahtarın hangi siteye gideceğine karar verir. Kurallar, sırayla:
1. `named` = `--url` veya env `ANSEKAI_URL`; `written` = `config.url`.
2. İkisi de var ve origin'leri farklı: dur ("The key only goes to the site you name").
3. Adlandırılmamış, dosyada yazılı bir url var ve env `CI` ayarlı: dur ("In CI set ANSEKAI_URL next to the key"). Neden: bir pull request dosyadaki url'yi değiştirip CI'da anahtarı çalabilir.
4. Hiçbir yerde url yok: dur.
5. Url HTTPS olmalı; HTTP yalnızca `localhost`, `127.0.0.1`, `[::1]` için olabilir.
6. Onu yalnızca dosya adlandırıyorsa, bu makine değilse ve kişi onu daha önce hiç adlandırmadıysa (`knowsSite`): `io.confirm` ile sorar, evet yoksa durur ("The key didn't go to ..."). Neden: bir pull request dosyadaki url'yi değiştirebilir ve CLI'ı o dalda çalıştıran kişi anahtarı oraya gönderirdi.
Url metnini verildiği gibi döndürür. 6. kural yüzünden asenkrondur. İç yardımcı `origin(address)`, `new URL(address).origin` döndürür veya "isn't the address of a site" ile durur. `connect` tarafından çağrılır.

#### `connect(io, flags, config)`
Her komutun kullandığı bağlamı (context) kurar. `ANSEKAI_DEPLOY_KEY` gerekir (yoksa Stop). `siteFor`'u çağırır, `Api(url, key, io.fetch)` oluşturur, sonra `/api/deploy/whoami` adresine GET yapar. 401, "The key isn't one of <url>, or it was deleted" olur; diğer hatalar yukarı geçer. Anahtarı tanıyan bir site, bu makine ve CI dışında, `rememberSite` ile saklanır: buraya gelmek için adı verilmiş ya da onaylanmıştır, bundan sonra dosya onu tek başına adlandırabilir. `config.game` ayarlıysa ve anahtarın ait olduğu `gameId`'den farklıysa durur (başka bir oyunun anahtarına karşı koruma). `{api, who, game, url}` döndürür. `who`, `game` (ad), `gameId`, `key` (anahtarın adı) ve `scopes` içerir. Bu, her komutun ilk ağ çağrısıdır, yani kötü bir anahtar başka hiçbir şeyden önce durdurulur.

#### `needs(context, scope, what)`
Scope, `who.scopes` içinde değilse "The key "<name>" can't <what>. Give it <scope> on the Settings page of the game." ile durur.

#### `remoteOf(context, kind)`
Türün listesini GET eder ve öğe adından listelenen öğeye (`id`, `name`, `liveVersion` ve sunucu listeliyorsa `tickRate` gibi ayarlar) bir `Map` döndürür.

#### `detailOf(context, kind, id)`
Tek bir öğeyi GET eder ve detay nesnesini döndürür (beklenen alanlar: `source`, `graph`, `savedIsLive`).

#### `changedSettings(entry, item)`
`ansekai.json` içinde yazılı olup oyunun değerinden farklı olan ayarları döndürür (`item?.[key] !== value`); `createOnly` anahtarlarını atlar. Not: liste öğesinde katı `!==` ile karşılaştırır, yani listenin göstermediği bir ayar her zaman değişmiş sayılır (belirsiz: gerçek panelin her ayarı listeleyip listelemediği; test sunucusu yalnızca `tickRate`'i listeler).

#### `pick(entries, names)`
`names` boşsa tüm girdileri döndürür. Değilse, herhangi bir ad girdilerde yoksa durur ("X isn't in ansekai.json") ve adı `names` içinde olan girdileri döndürür (bir ad türler arasında eşleşir: aynı ada sahip bir plugin ve bir loop'un ikisi de seçilir).

#### `title(entry)`
`"<label> <name>"`, örneğin `plugin profile`; tüm mesajlarda kullanılır.

#### `whoami(io, flags)`
Yapılandırma varsa okur (hatalar yok sayılır), bağlanır ve `<game> (<gameId>) on <url>` ile `key "<name>": <scopes>` yazdırır. 0 döndürür. Hiçbir scope gerekmez.

#### `status(io, flags)`
Yapılandırma ve `read` scope'u gerekir. Her tür için uzak listeyi alır ve yapılandırmadaki her girdi için bir satır yazdırır:
- yerel dosya yoksa `<file> is missing`;
- oyunda bu adda öğe yoksa `new, push makes it`;
- metin farklıysa veya createOnly olmayan bir ayar farklıysa `changed here`;
- metin eşit ama `detail.savedIsLive` false ise `saved, not live`;
- `live`.
Detayda bir graf varsa ` (drawn in Kumi)` ekler. Sonra yapılandırmada olmayan her oyun öğesi için bir satır yazdırır: `only on the game, pull --all brings it`. Her zaman 0 döndürür (farklar bir hata değildir). Var olan her öğenin detayını tek tek yükler (büyük oyunlarda çok sayıda çağrı).

#### `push(io, flags, names)`
Yapılandırma, `read` ve `write` scope'ları gerekir (`--publish` ile `publish` da). 1. Aşama, planlama (değişiklik yok): seçilen her girdi için yerel dosyayı oku (eksikse tüm push için Stop), uzak öğeyi bul, detayını yükle, Kumi ile çizilip çizilmediğini hatırla, `changedSettings`'i hesapla. Eylem: oyunda böyle bir öğe yoksa `create`; metin farklıysa, bir ayar değiştiyse veya öğenin grafı varsa `save`; aksi halde `none`. `publish`, `--publish` verildiğinde ve (eylem none değilse veya kaydedilen kod henüz canlı değilse) true olur.
Herhangi bir öğenin grafı varsa ve `--replace-graph` ayarlı değilse, listeyle Stop ("Pushing code makes it code and the graph goes"). 2. Aşama, iş: yapılacak bir şey yoksa "Everything is saved and live." (`--publish` ile) veya "Everything is saved. --publish puts it live." yazdırır ve 0 döndürür. `--dry-run` ile her adım için `would make/save [and publish] <title>` yazdırır ve hiçbir şey gönderilmez. Aksi halde her adım için:
- create: `{gameId, name, source, ...settings}` ile POST `create` (cevaptaki id publish için kullanılır), `made ...` yazdırır;
- save: `{gameId, <idField>: id, source, ...settings (createOnly removed), graph: null if it had one}` ile POST `save`, `saved ...` yazdırır;
- publish: POST `publish`, `published ...` yazdırır; cevapta `liveVersion` varsa `, version N` ekler.
Bir adımdaki `ApiError`, `explain` ile stderr'e yazdırılır ve döngü sonraki adımla devam eder; başka her hata yukarı yayılır. Herhangi bir adım başarısız olduysa 1, aksi halde 0 döndürür. Başarısız bir create'in publish'i denenmez (aynı try bloğu). Atomik değildir: bazı öğeler kaydedilmiş, diğerleri kaydedilmemiş olabilir.
Not: `--dry-run` oyuna bakar (okur), yalnızca yazmaları atlar. Grafı olan bir dry-run, `--replace-graph` yoksa yine durur.

#### `pull(io, flags, names)`
Yapılandırma ve `read` gerekir. `--all` ile yapılandırmada olmayan her oyun öğesi `server/<kind>/<name>.luau` dosyasıyla eklenir (yapılandırma yeniden yazılır ve "added what the game has to ansekai.json" yazdırılır). Sonra her tür ve seçilen girdi için: oyunda öğe yoksa "not on the game yet, push makes it" yazdırır; yerel dosya oyunun kaynağına eşitse atlar; dosya farklı metinle varsa ve `--force` yoksa, atlanmış sayar ve stderr'e "has changes here, --force writes over them" yazdırır; aksi halde dosyayı yazar (graf varsa ", it is drawn in Kumi on the panel" der; Kumi grafının kendisi çekilmez, yalnızca kaynak Luau çekilir). Herhangi bir dosya atlandıysa 1, aksi halde 0 döndürür. `pick`, `--all` yeni girdileri ekledikten sonra girdilere uygulanır, yani `pull --all newname` çalışır. Not: `pull`, `config` nesnesini değiştirir (`??=` boş gruplar oluşturur); bu yalnızca bir şey eklendiğinde yazılır.

#### `init(io, flags)`
`ansekai.json` varsa ve `--force` verilmemişse durur ("already here, pull --all adds what the game has"). Yapılandırma olmadan bağlanır (yani `--url` veya `ANSEKAI_URL` gerekir), `read` gerekir, her oyun öğesi `server/<kind>/<name>.luau` dosyasına eşlenmiş şekilde `{url, game, plugins, rooms, loops}` kurar, yazar, "made ansekai.json for <game>" yazdırır, sonra tüm dosyaları yazmak için `pull`'u `all: false` ile çalıştırır (ama `--force` gibi diğer bayraklar korunur). Yazılan `url`, şu anda kullanılandır. `pull`'un çıkış kodunu döndürür.

#### `explain(error, url)`
Bir `ApiError`'u tek cümleye çevirir: `unreachable` "can't reach <url>: <message>" olur; `code_error` (oyun Luau'yu reddetti, örneğin publish sırasında sözdizimi hatası) sunucunun `message`'ını gösterir; 404 durumu "the game said <code>, the key may lack the scope for it" olur (panel, anahtarın scope'u olmadığı rotaları 404 ile cevaplayarak gizler); diğer her şey "the game answered <status> <code>" olur. `push` ve `main` tarafından çağrılır.

#### `main(argv, io)` (dışa aktarılan)
Tek dışa aktarım. Ayrıştırır, komut yoksa usage yazdırır ve 2 döndürür; `--help` veya `-h` komuttan sonra gelirse (`ansekai push --help`) ya da komut `help` kelimesiyse 0 döndürür. Not: ilk argüman her zaman komut sayılır, yani tek başına `ansekai --help` ve `ansekai -h` "Unknown command" olur (1 döndürür). `init`, `status`, `push`, `pull`, `whoami` komutlarına yönlendirir; bilinmeyen komut usage'lı bir Stop'tur. `Stop`, `ConfigError` ve `FileError`'u yakalar (mesajı yazdırır, 1 döndürür) ve `ApiError`'u yakalar (`explain` yazdırır, 1 döndürür; gösterilen url `--url` veya "the site" kelimeleridir). Diğer hatalar (hatalar, EACCES gibi dosya sistemi hataları) yeniden fırlatılır. `bin/ansekai.mjs` ve her test tarafından çağrılır. `io` nesnesi gerçek fetch'i değiştirmek için bir `fetch` (yalnızca bir test ayarlar) ve kişiye soran bir `confirm` taşıyabilir; o yoksa cevap hayırdır.

### `test/cli.test.mjs` — sahte bir panelle uçtan uca testler

`node:test` kullanır (`npm test` ile çalışır; bu `node --test "test/*.test.mjs"`'dir). `cli.mjs`'in mock'u yoktur: rastgele bir portta `127.0.0.1` üzerindeki gerçek bir HTTP sunucusu paneli oynar.

#### Test yardımcıları
- `game`, `state`, `keyOf`: sabit bir oyun id'si, bellek (`scopes`, tür başına `items`, `calls` günlüğü) ve tür başına id alanı adı.
- `item(kind, name, source, extra)`: bir öğe ekler (`id` = `<kind>-<name>`, `live: null`, `versions: 0`, `graph: null`).
- `view(thing)`: liste şekli: `id`, `name`, `liveVersion` (veya null), varsa `tickRate`.
- `before`: sahte sunucuyu başlatır. Yalnızca `ansekai_dk_good` anahtarını kabul eder (aksi halde whoami için 401, başka yerlerde 404; gerçek panelin rotaları gizlemesi gibi), `METHOD path` bilgisini `state.calls` içine kaydeder, `/api/deploy/whoami`, liste, detay (`savedIsLive` = live, source'a eşit) ve create / save / publish çağrılarına cevap verir. `syntax error` içeren bir kaynak, publish'in 400 `code_error` cevabı vermesine yol açar.
- `home`: `XDG_CONFIG_HOME` olarak verilen geçici bir klasör, böylece testler onları çalıştıranın sitelerine hiç dokunmaz.
- `after`: sunucuyu kapatır ve `home`'u siler.
- `folder()`: geçici bir dizin oluşturur ve testlerden sonra kaldırır.
- `run(cwd, args, key, env, rest)`: `main`'i yakalanmış çıktıyla çağırır, `rest` `io` içine girer (`fetch`, `confirm`); `{code, out, err}` döndürür. Boş anahtar, anahtar ayarlanmamış demektir.

#### Testler
- "init writes ansekai.json and the code the game has": init tam yapılandırmayı ve dosyaları yapar; ikinci bir init "already here" der.
- "push saves what changed, makes what is new, and publish puts it live once": dry run `would ...` yazdırır ve hiçbir şeyi değiştirmez; push kaydeder ve yapar (Windows satır sonları `\n`'ye çevrilir; yeni bir loop `tickRate`'ini alır); status "saved, not live" gösterir; `push --publish` yayımlar (sürüm 1); ikincisi "Everything is saved and live." der (yeni sürüm yok); status `live` gösterir.
- "a graph of Kumi is never pushed over without asking": push reddedilir (kod 1, kaynak değişmez); `--replace-graph` push eder ve grafı temizler.
- "errors are sentences": anahtar yok, yanlış anahtar ("isn't one of"), bilinmeyen ad, eksik dosya, publish'te kötü Luau (`plugin broken: [string "broken"]:1: syntax error`), eksik `write` scope'u, yapılandırmada yanlış oyun id'si, bir plugin'in kabul etmediği bir ayar.
- "pull keeps changes here unless forced and adds what the game has with --all": `--force` olmadan çıkış 1 ve dosyaya dokunulmaz; `--force --all` ile dosyanın üzerine yazılır, yapılandırmaya `weather` loop'u eklenir ve dosyası yazılır.
- "a file stays inside the repository, by a path or by a link": `../secret`, `/etc/passwd`, `server/../../secret`, `C:\Windows\win.ini` reddedilir; dışarıdaki bir dosyaya symlink reddedilir ve dışarıdaki dosya değiştirilmez.
- "pull and init write through no link that leaves the repository or leads nowhere": hedefi olmayan bir bağlantı, yolda böyle bir klasör, dışarıdaki bir klasör ve bağlantı olan `ansekai.json` reddedilir ve dışarıda hiçbir şey oluşturulmaz; içeride kalan bir bağlantı ve eksik klasörler çalışır.
- "ansekai.json alone sends the key only to a site the person named before": evet denmeden hiçbir istek yapılmaz; bir kez `--url` verdikten ya da evet dedikten sonra dosya yeterlidir; dosyadaki başka bir url için yeniden sorulur.
- "the key goes only to the site the person named, over HTTPS": çakışan url'ler ve `ANSEKAI_URL` olmadan CI, herhangi bir istekten önce durur (`state.calls` boş kalır); yerel olmayan bir sunucuya düz `http://` reddedilir; CI'da aynı url'yi adlandırmak çalışır.

Not: testler tek bir `state`'i paylaşır ve sırayla çalışır; sonraki testler önceki testlerin yaptığı öğelere dayanır (örneğin init testinde yapılan `profile` plugin'i ve `weather` loop'u), yani sırayı değiştirmek veya birini tek başına çalıştırmak başarısız olabilir (belirsiz: sırayla yazılmışlar ve yalıtılmış değiller).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlam |
| --- | --- | --- |
| `ANSEKAI_DEPLOY_KEY` | ortam değişkeni | Deploy key; her komut için gerekli. |
| `ANSEKAI_URL` | ortam değişkeni | Site; CI'da, başka yerde de bir kez gerekli (ya da `--url`). |
| `sites.json` | `$XDG_CONFIG_HOME/ansekai`, `%APPDATA%\ansekai` ya da `~/.config/ansekai` içinde | Kişinin adını verdiği siteler. |
| `CI` | ortam değişkeni | Ayarlıysa yalnızca `ansekai.json` içindeki url reddedilir. |
| `--url` | bayrak | Site; ikisi de varsa `ansekai.json` url'sinin origin'iyle eşleşmeli. |
| `configName` | `ansekai.json` | Çalışma dizinindeki yapılandırma dosyası. |
| plugins ayarları | yok | Girdi yalnızca `file`'a sahip olabilir. |
| rooms ayarları | `tickRate`, `maxPlayers`, `emptyClose`, `lifetime`, `matchSize`, `matchWait`, `playersOpen` | Bir room template girdisinde izin verilen anahtarlar (değerler olduğu gibi geçirilir; anlamı panelde, burada denetlenmez). |
| loops ayarları | `tickRate` (createOnly) | Bir loop yapılırken kullanılır, save sırasında yok sayılır. |
| Çekilen dosya yolu | `server/<kind>/<name>.luau` | `init` ve `pull --all` dosyaları buraya koyar. |
| Rotalar | `/api/deploy/whoami`; `/api/game/plugins`, `/plugin`, `/plugins/create|save|publish`; `/api/game/rooms`, `/room-template`, `/rooms/templates/create|save|publish`; `/api/game/loops`, `/loop`, `/loops/create|save|publish` | Kullanılan panel API'si. |
| Çıkış kodları | 0 tamam; 1 sorun veya bir adım başarısız; 2 komut yok | `main`'in dönüş değeri. |
| `not_json` metni | ilk 200 karakter | Hata gövdesinde saklanır. |
| Scope'lar | `read`, `write`, `publish` | `status`/`pull`/`init` read ister; `push` read+write ister; `--publish` ayrıca publish ister. |

## Isıran şeyler (Things that bite)

- Anahtarın nereye gideceğine asla depo karar vermesin: `CI` ayarlıyken `ANSEKAI_URL` ayarlamak zorundasınız, başka yerde sitenin adı bir kez verilmiş olmalı. CI dışında terminalsiz çalışan bir betik ilk seferinde `ANSEKAI_URL` ya da `--url` ister. `ANSEKAI_URL` ile dosyadaki url'nin origin'leri farklıysa araç reddeder.
- Düz HTTP yalnızca `localhost`, `127.0.0.1`, `[::1]` için çalışır.
- Önce anahtar denetlenir (`/api/deploy/whoami`), sonra anahtarın oyun id'si yapılandırmadaki `game` ile karşılaştırılır.
- Kumi ile çizilmiş bir öğe, `--replace-graph` olmadıkça tüm push'u engeller; ardından graf silinir (save içinde `graph: null`) ve bu araçla geri getirilemez. `pull` yalnızca üretilmiş Luau kaynağını yazar, grafı asla yazmaz.
- Planlama ilk yazmadan önce tamamlanır, ama yazmalar bir işlem (transaction) değildir: 2. öğe başarısız olursa 1. öğe kayıtlı kalır. Çıkış kodu o zaman 1'dir.
- `--publish` ile `push` yalnızca değişen veya kaydedilmiş-ama-canlı-olmayan öğeleri yayımlar, böylece tekrarlanan çalıştırmalar yeni sürüm üretmez.
- Bir publish `code_error` ile (kötü Luau) başarısız olabilir; öncesindeki save kalır. Mesaj oyunun kendi mesajıdır.
- Oyundan gelen 404 çoğu zaman eksik bir scope anlamına gelir (rotalar gizlenir), `explain`'in dediği gibi.
- Ayar adları değil, girdi adları tür bazında eşleşir: `names` içindeki bir ad, o adı taşıyan tüm türlerin girdilerini seçer.
- Satır sonları: dosyalar `\n` ile karşılaştırılır ve gönderilir; push edilen bir Windows dosyası `\n` ile ulaşır.
- Deponun dosyalarını yalnızca `src/files.mjs` ile okuyun ve yazın: eksik bir dosya ile hiçbir yere gitmeyen bir bağlantı `readFile` için aynı görünür.
- `createOnly` ayarlar (loop `tickRate`) loop bir kez var olduktan sonra push ile asla değiştirilmez; hızı değiştirmek panelde yapılır.
- `package.json` yalnızca `bin` ve `src` yayımlar; testler gönderilmez.
- Testler durumu paylaşır ve sıraya bağlıdır.

## Nasıl değiştirilir

1. **Yeni bir komut ekleme** (örneğin `diff`): `src/cli.mjs` içinde `readConfig`, `entriesOf`, `connect`, `needs`, `remoteOf`, `detailOf` kullanan bir `async function diff(io, flags, names)` yazın; `main` içindeki `switch`'e bir `case "diff":` ekleyin; `usage`'a bir satır ekleyin; `test/cli.test.mjs` içine `run(cwd, ["diff"])` ile bir test ekleyin. 0 veya 1 döndürün. Beklenen sorunlar için `Stop` fırlatın.
2. **Yeni bir bayrak ekleme**: `flags`'e bir alan ve `parse` içine bir `case` ekleyin (`src/cli.mjs`), `usage`'a ekleyin, sonra komutta `flags.<name>` kullanın.
3. **Bir room template'e veya loop'a yeni ayar ekleme**: o türün `settings` listesine anahtarı ekleyin (`src/kinds.mjs`; bir save'in değiştirmemesi gerekiyorsa `createOnly`'ye de). Panelin create/save rotalarının onu kabul ettiğini ve doğru `status`/`push` karşılaştırması için liste cevabının alanı içerdiğini denetleyin (`changedSettings`'e bakın). Bir test durumu ekleyin.
4. **Yeni bir kod türü ekleme** (dördüncü): `src/kinds.mjs` içindeki `kinds`'a tüm alanlarla (`label`, `list`, `listed`, `detail`, `detailed`, `idField`, `create`, `save`, `publish`, `settings`, `createOnly`) bir girdi ekleyin; `kindNames` onu alır ve `entriesOf`, `status`, `push`, `pull`, `init` değişmeden çalışır; tek istisna `init`'in `{ plugins: {}, rooms: {}, loops: {} }` nesnesini elle kurmasıdır (yeni grubu oraya ekleyin) ve `test/cli.test.mjs` içindeki test sunucusunun onun için rotalara ihtiyacı vardır.
5. **Sitenin ne olması gerektiğini değiştirme**: yalnızca `src/cli.mjs` içindeki `siteFor`'u düzenleyin ve "the key goes only to the site the person named" ve "ansekai.json alone sends the key only to a site the person named before" testlerini yeşil tutun.
