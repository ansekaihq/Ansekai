# frontend-kumi — bölüm 2: düğüm kataloğu (`nodes.ts`)

## Bu bölüm nedir

Ansekai oyunlar için bir backend'dir. Oyun sahipleri Luau (küçük ve güvenli bir betik dili) ile küçük sunucu programları yazar. Bu programlar üç türdendir: **plugin** (bir istemci onu çağırdığında, bir oyuncu hook'u (hook, olaya takılan kanca) tetiklendiğinde ya da bir zamanlayıcı çaldığında çalışan kod), **loop** (her tick'te çalışan kod; tick, tekrar eden bir saatin tek adımıdır) ve **room** (tek bir canlı maçı yürüten kod: oyuncular katılır, mesaj gönderir, ayrılır). **Kumi** bunları yazmanın görsel yoludur: Luau yazmak yerine kutuları (düğümleri) bir tuvalin (canvas) üzerine sürükler ve birbirine bağlarsınız. Editör daha sonra grafiği Luau'ya çevirir.

Bu bölüm tek bir dosyadır: `Ansekai/frontend/src/lib/kumi/nodes.ts`. Editörün sunabileceği her düğümün **kataloğudur**. Kendi başına hiçbir şey çizmez ve hiçbir şey derlemez. Her düğüm türü için şunları söyler: adı, kategorisi, hangi türlerin (plugin, loop, room) onu kullanabileceği, hangi pinlere (girişler ve çıkışlar) sahip olduğu, hangi ayarlara (alanlara) sahip olduğu ve dönüştüğü Luau metnini veren küçük bir fonksiyon. Dosyanın başındaki yorum, kataloğun yalnızca sandbox'ta (Luau'nun çalıştığı kısıtlı ortam) gerçekten var olanları içerdiğini söyler, tıpkı kod editörünün tamamlamaları gibi.

Kataloğu başka dosyalar okur: `compile.ts` (grafikten Luau'ya), `import.ts` (Luau'dan tekrar grafiğe), `layout.ts` (düğümleri otomatik yerleştirme), `compile.test.ts` (testler), `import.test.ts` ve `layout.test.ts` (daha fazla test), panel bileşeni `app/dashboard/games/[gameId]/kumi-area.tsx` (editör arayüzü) ve `app/dashboard/games/[gameId]/script-area.tsx` (`defaultValues` ve `nodeDef` kullanır). `KumiKind`, `PinType` ve `Value` türleri `./graph.ts` dosyasından gelir.

## Baştan sona nasıl çalışır

```
nodes.ts builds small helpers (event, statement, api, pure, binary, library, method, reading, adder)
   |
   v
each helper returns a NodeDef (a plain object with functions inside)
   |
   v
lists: events, flow, variables, values, math, logic, texts, tables, physics, services (with Send mail), room
   |
   v
nodeDefs = all lists joined (room category forced to kind "room")
nodeDef  = Map from type string to NodeDef
   |
   +--> kumi-area.tsx: shows the palette (filter by kinds, search by title/category/info),
   |                   draws pins from def.inputs(values) / def.outputs(values), shows def.fields
   +--> compile.ts:   uses def.shape to pick how to emit code, calls def.expression / def.call / def.event
   +--> import.ts:    runs every pure/statement def with fake inputs to learn what Luau text it makes,
   |                  then matches real Luau code against those templates
   +--> layout.ts:    uses def.symbol and def.shape for sizing and ordering
```

Dört **şekil** (shape) bir düğümün nasıl davrandığını belirler:

- `event`: bir programın giriş noktası ("On start", "On call"). Bir Luau fonksiyonu açar. Girişi yoktur ve ilk çıkışı bir exec pinidir ("sıradakini çalıştır" oku).
- `statement`: bir şey yapan adım (API'yi çağırır). Bir `run` exec girişi ve bir `next` exec çıkışı vardır. Luau metnini `call` fonksiyonu verir. İlk değer çıkışı, çağrının döndürdüğü şeyi tutar.
- `pure`: Add veya Number gibi yan etkisi olmayan bir değer. Exec pini yoktur. `expression` fonksiyonu, başka kodun içine yapıştırılan bir ifade (expression) verir.
- `flow`: Branch ve For each gibi kontrol düğümleri. `call` veya `expression` yoktur; Luau'yu derleyici (`compile.ts`) kendisi yazar.

Küçük bir örnek. A'sı `x`'e, B'si `5`'e bağlı "Add" düğümü `(x + 5)` olur. B bağlı değilse metin `(x + nil)` olur: bağlanmamış bir giriş `nil`'e çevrilir.

## Dosyalar

### `Ansekai/frontend/src/lib/kumi/nodes.ts` — tüm Kumi düğümlerinin kataloğu

Tek dosya, sınıf yok. Bazı türleri, iki yardımcı fonksiyonu, `hooks` listesini, `nodeDefs`, `nodeDef` ve `defaultValues`'u dışa aktarır. Geri kalanlar özel (private) yardımcılar ve kaynak sırasındaki özel listelerdir.

#### `Pin` (tür, dışa aktarılır)
Bir düğümdeki tek bir bağlantı noktası. `id` kenarlarda (edge) kullanılan addır, `label` ekranda gösterilir (boş etiket, metin yok demektir), `type` bir `PinType`'tır (`exec`, `any`, `number`, `string`, `boolean`, `table`, `vector`, `world`, `body`, `world2d`, `body2d`). `optional` şu demektir: hiçbir şey bağlı değilse çağrı `nil` alır ya da argüman atlanır. Derleme, içe aktarma ve editör tarafından kullanılır.

#### `Field` (tür, dışa aktarılır)
Düğümün kendi üzerinde gösterilen bir ayar (tel değil). `id`, `label`, `type` (`text`, `number`, `boolean` veya `select`), `options` (yalnızca `select` için), `default` (bir `Value`: metin, sayı, boolean veya null) ve `hidden`: başka bir alanın doldurduğu, kimsenin yazmadığı alan, editör bunu göstermez. Örnek: "On call" olayının varsayılanı `myCall` olan bir `name` metin alanı vardır.

#### `Category` (tür, dışa aktarılır)
Paletteki grup adı: Events, Flow, Variables, Values, Math, Logic, Text, Tables, Physics, Physics 2D, Player Data, Realtime, Files, Cache, Rooms, Mail, This room, Server. Dikkat: "Log" "Server" içindedir; "Random" ve "Now" ise "Math" içindedir.

#### `Args` (tür, dışa aktarılır)
Bir düğümün kod fonksiyonunun aldığı şey. `in`, bir giriş pini id'sini ona ulaşan Luau ifadesine eşler (hiçbir şey bağlı değilse `undefined`). `values` düğümün alan değerlerini tutar.

#### `EventCode` (tür, dışa aktarılır)
Bir olay düğümünün fonksiyonunu nasıl yazdığı. `head(values)` fonksiyonu açar, `tail(values)` kapatır, `outputs` bir çıkış pini id'sini fonksiyonun içinde onu okuyan Luau metnine eşler (örneğin `player`, `ctx.player` olur) ve `key(values)` bir metin döndürür; aynı anahtara sahip iki olay bir grafikte birlikte bulunamaz (bu yüzden ikinci bir "On start" reddedilir). Bu kontrol burada değil, derleyicidedir.

#### `NodeDef` (tür, dışa aktarılır)
Bir düğüm türünün tam tanımı: `type` (benzersiz metin id), `title`, `category`, `info` (yardım metni, aramada da kullanılır), `kinds` (plugin/loop/room içinden hangilerinin kullanabileceği), `shape`, `inputs(values)` ve `outputs(values)` (fonksiyonlardır, çünkü bazı düğümler pinlerini alanlarına göre değiştirir), isteğe bağlı `fields`, isteğe bağlı `symbol` (iki girişli bir operatör; A'nın altında ve B'nin üstünde simgesi olan küçük bir düğüm olarak çizilir) ve şekle göre `expression`, `call` veya `event`'ten biri.

#### `all` (sabit, özel)
`["plugin", "loop", "room"]`. Çoğu düğüm için varsayılan `kinds`.

#### `hooks` (sabit, dışa aktarılır)
`["player.registered", "player.signed_in", "player.verified"]`. Bir plugin'in dinleyebileceği hook adları. `player.verified`, oyuncu e-postasını bir kodla kanıtladığında çalışır. "On hook" seçim (select) alanında kullanılır; ayrıca `import.ts` ve `kumi-area.tsx` tarafından da içe aktarılır.

#### `exec(id = "next", label = "")` (fonksiyon, özel)
Bir exec pini oluşturur. Varsayılan id `next`'tir. Statement'lar giriş için `exec("run")` kullanır.

#### `pin(id, label, type, optional = false)` (fonksiyon, özel)
Normal bir pin oluşturur.

#### `fixed(pins)` (fonksiyon, özel)
Her zaman aynı pinleri döndüren bir fonksiyon döndürür. Pinler hiç değişmediğinde `inputs`/`outputs` için kullanılır.

#### `argumentList(values)` (fonksiyon, dışa aktarılır)
Çağrı argümanlarını virgülle birleştirir. Ortadaki eksik bir argüman `nil` olur; sondaki eksik argümanlar atılır. Örnek: `["a", undefined, "c"]` `a, nil, c` verir; `["a", undefined]` `a` verir. `api`, `library`, `method`, `adder` tarafından kullanılır. Neden: Luau fonksiyonları sondaki bir nil'i ve eksik bir argümanı aynı sayar, bu yüzden onları atmak kodu kısa tutar.

#### `luauString(text)` (fonksiyon, dışa aktarılır)
Bir JS metnini tırnaklı bir Luau metin değişmezine (string literal) çevirir. `"` ve `\` karakterlerini kaçırır (escape), `\n`, `\r`, `\t` yazar ve diğer kontrol karakterlerini (32'nin altındaki kodlar ve 127) `\007` gibi üç haneli onluk bir kaçışla yazar, böylece arkasından gelen bir rakam kendi başına bir karakter kalır. ASCII dışı olanlar dahil geri kalan her şey olduğu gibi bırakılır. Buradaki alan tabanlı düğümler ve `compile.ts` (buradan içe aktarır) tarafından çağrılır.

#### `text(values, id)` (fonksiyon, özel)
Bir alanı metin olarak okur; eksik veya null bir değer boş metin olur.

#### `event(type, title, kinds, info, outputs, code, fields = [])` (fonksiyon, özel)
Bir olay düğümü oluşturur. Kategori her zaman "Events", şekil `event`'tir, giriş yoktur, çıkışlar bir exec `next` pini ve ardından verilen pinlerdir.

#### `statement(type, title, category, kinds, info, inputs, outputs, call, fields = [])` (fonksiyon, özel)
Bir statement düğümü oluşturur: girişler `run` exec ve ardından verilen girişlerdir; çıkışlar exec `next` ve ardından verilen çıkışlardır. `call` fonksiyonu adımın Luau metnini döndürür. İlk değer çıkışı, çağrının döndürdüğünü alır.

#### `api(type, title, category, kinds, info, path, inputs, outputs)` (fonksiyon, özel)
Bir sunucu API fonksiyonunu çağıran statement. Girişler sırayla argümanlardır. Üretilen metin: `argumentList` üzerinden `path(arg1, arg2, ...)`. Örnek: `data.get`, `ansekai.data.get(player, key)` verir.

#### `pure(type, title, category, info, inputs, output, expression, fields = [])` (fonksiyon, özel)
Bir pure düğüm oluşturur (`kinds` her zaman all, tek çıkış pini).

#### `binary(type, title, category, operator, symbol, info, input, output)` (fonksiyon, özel)
`a` ve `b` girişleri ile `result` çıkışı olan bir pure düğüm. Metin: `(a operator b)`, eksik girişler için `nil`. Ayrıca `symbol` ayarlar, böylece editör onu küçük bir operatör düğümü olarak çizer. Örnek: Add `(1 + 2)` verir.

#### `library(type, title, category, info, fn, inputs, output)` (fonksiyon, özel)
Bir Luau kütüphane fonksiyonunu çağıran pure düğüm: `fn(args)`. Örnek: Floor `math.floor(x)` verir.

#### `phases(kinds)` (fonksiyon, özel)
Verilen türler için üç yaşam döngüsü olayını döndürür:
- `start` "On start": `ansekai.start(function(ctx)` ... `end)`. Başlangıçta bir kez çalışır.
- `tick` "On tick": `ansekai.tick(function(ctx, seconds)`. `seconds` (adım süresi) ve `count` (`ctx.tick` olarak okunur) çıkışlarını verir. Info metni, değişkenlerin tick'ler arasında değerlerini koruduğunu söyler.
- `stop` "On stop": `ansekai.stop(function(ctx)`. Durdurulurken bir kez çalışır; info, bir çökmenin bunu atladığını söyler.
Her birinin sabit bir anahtarı (`start`, `tick`, `stop`) vardır, bu yüzden bir grafik her birinden bir tane tutabilir. `["loop", "room"]` ile bir kez kullanılır.

#### `roomEvent(name, title, info, outputs, parameters)` (fonksiyon, özel)
`room.<name>` adlı, yalnızca room'a ait bir olay oluşturur. Head, `ansekai.on("<name>", function(<parameters>)` biçimindedir. Çıkış pini id'leri aynı zamanda parametre adlarıdır (`outputs` eşlemesi pin id'lerinden oluşturulur). Anahtar, addır.

#### `events` (sabit liste, özel)
Olay düğümleri sırayla:
- `rpc` "On call" (yalnızca plugin): `ansekai.rpc("<name>", function(ctx, params)`. `player` (`ctx.player`) ve `params` çıkışlarını verir. Alanlar: `name` (varsayılan `myCall`) ve `public` ("Without a player", varsayılan false). `public` açıkken tail `end, { public = true })` olur. Cevabı, Return'ün verdiği şeydir. Anahtar `rpc:<name>`.
- `hook` "On hook" (yalnızca plugin): `ansekai.on("<hook>", function(ctx, event)`. `player` çıkışı `event.player`'dır. `hook` alanı, `hooks` üzerinden bir select'tir. Anahtar `hook:<hook>`.
- `job` "Every few seconds" (yalnızca plugin): `ansekai.every("<name>", <seconds>, function()`. Saniye değeri `Math.max(1, Number(seconds) || 60)` olur, yani en az 1, boşsa ya da sayı değilse 60. Info metni "en fazla her 60 saniyede" der (belirsiz: kod sayıyı 60 ile sınırlamıyor; ifade sunucu sınırını anlatıyor olabilir). Alanlar `name` (varsayılan `myTimer`) ve `seconds` (varsayılan 60). Anahtar `job:<name>`.
- loop ve room için üç faz olayı.
- `room.join` "On join" (`ctx, player`), `room.leave` "On leave" (bağlantı koptuğunda da), `room.message` "On message" (`ctx, player, message`, `message` türü `any`).

#### `flow` (sabit liste, özel)
Kontrol ve yardımcı düğümler:
- `branch` "Branch": `condition` girişi, `true` ve `false` exec çıkışları.
- `sequence` "Sequence": çıkışlarını birbiri ardına çalıştırır. `count` alanı (varsayılan 2); çıkışlar `then0`... olur ve sayı 2 ile 8 arasına sıkıştırılır (`Math.min(8, Math.max(2, Number(count) || 2))`).
- `forEach` "For each": `table` girişi; `body` exec, `key`, `value`, `done` exec çıkışları.
- `forRange` "For range": `first`, `last`, isteğe bağlı `step` girişleri; `body`, `index`, `done` çıkışları.
- `return` "Return": isteğe bağlı `value`; çıkış yok. Bir çağrıda değer, istemcinin cevabıdır.
- `fail` "Fail" (statement, kategori Flow): `ansekai.fail(code)`, kod bağlı değilse varsayılan `"failed"`. Info: çalışmayı durdurur, yazmaları geri alır, kodu bildirir (küçük harfler, rakamlar ve `_`).
- `log` "Log" (statement, kategori Server): `ansekai.log(value)`; bağlı değilse nil.
Bu flow düğümleri için Luau'yu derleyici yazar (`call`'ları yoktur).

#### `variables` (sabit liste, özel)
- `getVariable` "Get" (pure, burada expression yok; değişkeni derleyici okur): `variable` alanı (burada seçeneksiz bir select; editör bunu grafiğin değişkenlerinden doldurur), `value` çıkışı (any).
- `setVariable` "Set" (şekil flow): `value` girişi, `next` ve `value` çıkışları. Bir loop veya room'da değişken tick'ler arasında kalır.

#### `values` (sabit liste, özel)
- `number`: `String(Number(value) || 0)`.
- `text`: `luauString(value)`.
- `boolean`: `true` veya `false`.
- `nil` "Nothing": `nil`.
- `vector` "Make vector": `vector.create(x, y, z)`.
- `vectorX`, `vectorY`, `vectorZ`: `<vector>.x` vb.; bağlı olmayan bir vector `vector.zero`'ya döner.
Not: liste `values` olarak adlandırılmıştır ve bu callback'lerin içinde gölgelenmeyi (shadowing) önlemek için parametre `{ values: v }` olarak yeniden adlandırılır.

#### `math` (sabit liste, özel)
Binary: `add` (+), `subtract` (−), `multiply` (×), `divide` (÷), `modulo` (`%`, "mod" olarak gösterilir), `power` (`^`). Library: `min`, `max`, `clamp`, `floor`, `ceil`, `round`, `abs`, `sqrt` (hepsi `math.*`). Statement'lar: `random` "Random", bağlı olmayan girişler için varsayılanları 1 ve 100 olan `math.random(min, max)` verir, tek değer çıkışı vardır; `time` "Now", `os.time()` verir (1970'ten beri saniye).

#### `logic` (sabit liste, özel)
Binary: `equal` (`==`), `notEqual` (`~=`), `less`, `lessEqual`, `greater`, `greaterEqual` (sayı girişleri, boolean çıkış); `and`, `or` (giriş any, çıkış any; Luau'nun `and`/`or`'u gibi çalışırlar, bu yüzden yalnızca true veya false değil, bir değer de verebilirler). Pure: `not`, `isNil` (`(v == nil)`), `orDefault` ("Or default": `(if v == nil then d else v)`, Luau'nun if-ifadesi).

#### `texts` (sabit liste, özel)
`join` ("Join": `(tostring(a) .. tostring(b))`, bağlı olmayan girişler boş metin olur), `toText` (`tostring`), `toNumber` (`tonumber`, sayı değilse nil), `length` (`string.len`, karakter değil bayt), `upper`, `lower`.

#### `keysOf(values)` (fonksiyon, özel)
Bir Make table düğümünün `keys` alanını okur: virgüllerden böler, boşlukları kırpar, yalnızca `^[A-Za-z_]\w*$` ile eşleşen adları (geçerli Luau adları) tutar ve yinelenenleri atar. Örnek: `"name, score, name, 9x"` `["name", "score"]` verir.

#### `tables` (sabit liste, özel)
- `makeTable` "Make table": girişler `keysOf`'tan oluşturulur (hepsi isteğe bağlı, tür any), çıkış `value`. `keys` alanının varsayılanı `name, score`. Metin: `{ name = a, score = b }`, bağlı olmayanlar için `nil`. Pinler bir alana bağlı olduğundan, alanı değiştirmek pinleri değiştirir.
- `emptyTable`: `{}`.
- `getField`: `(table)[key]`.
- `setField` (statement): `rawset(table, key, value)`.
- `count`: `rawlen(table)`, listeler için.
- `insert` "Add to list" (statement): `table.insert(list, value)`.
Bağlı olmayan table varsayılan olarak `{}` olur.

#### `missing` (sabit, özel)
`table.freeze({})`. Bir world veya body bağlı olmadığında kullanılır. Yorum, düğümün bunu zaten bildirdiğini söyler, ama kodun yine de geçerli Luau olması gerekir, bu yüzden zararsız dondurulmuş bir table kullanılır.

#### `method(type, title, category, info, self, name, inputs, outputs)` (fonksiyon, özel)
Bir world veya body üzerinde metot çağıran statement: `<self>:name(args)`. self pini girişler arasında ilk sıradadır. Bağlı olmayan self, `missing` kullanır.

#### `reading(type, title, category, info, self, name, output)` (fonksiyon, özel)
Argümansız bir metodu çağıran pure düğüm: `<self>:name()`. Yorum, onu ihtiyaç duyan düğüm çalıştığında body'yi okuduğunu söyler, bu yüzden değer her zaman "şimdiki" değerdir.

#### `motion` ve `sensor` (sabitler, özel)
Yeni body'ler için iki ortak alan. `motion` bir select'tir (`dynamic`, `static`, `kinematic`, varsayılan `dynamic`). `sensor`, "Sensor, only reports touches" adlı bir boolean'dır, varsayılan false.

#### `bodyOptions(args, keys)` (fonksiyon, özel)
Yeni bir body için seçenekler table'ını oluşturur: `keys` içindeki bağlı her giriş `key = expression` olarak, ardından `motion = "<motion>"` (boşsa `dynamic`'e döner), ardından açıksa `sensor = true`. Örnek: `{ size = s, motion = "dynamic" }`.

#### `adder(type, title, category, info, self, body, name, inputs)` (fonksiyon, özel)
Bir world'e body ekleyen statement: `<world>:name(<options table>)`. Yeni body'yi çıkış olarak verir. `motion` ve `sensor` alanları vardır. Not: girişler seçenekler table'ına konuma göre değil, adıyla girer.

#### `physicsNodes(dimensions)` (fonksiyon, özel)
3D (`2` false: önek `physics`, kategori "Physics", pin türleri `world`/`body`, Jolt Physics) veya 2D (önek `physics2d`, kategori "Physics 2D", türler `world2d`/`body2d`, Box2D) için tüm fizik düğüm kümesini oluşturur. Düğüm türleri `<prefix>.<name>`'dir. Şunları üretir:
- `world` "Make world" / "Make 2D world": `ansekai.<prefix>.world({ gravity = ..., maxBodies = ... })`, yalnızca bağlı girişler dahil edilir (boş metin olan bağlı bir değer dışarıda bırakılır). Bir değişkende tutulur ve her tick'te adımlanır (step).
- `addBox` (size vector), `addCircle` (2D) veya `addSphere` (3D) (radius), `addCapsule` (radius ve 2D'de `length` ya da 3D'de `height`). Hepsi isteğe bağlı `position` ve `mass` alır.
- `step(seconds)`, `hit` table'ı veren `raycast(from, to)`, `pairs` veren `contacts`, `body(id)` (id ile bulma), `bodyCount`.
- okumalar: `position`, `velocity`, `id`, `valid`, `active`.
- dönüş düğümleri farklıdır: 2D'de `angle`, `spin` (sayılar) ve `setAngle`, `setSpin` vardır; 3D'de `rotation`, `spin` (vector'ler) ve `setRotation`, `setSpin` vardır.
- `setPosition`, `setVelocity`, `addForce` ("Push"), `addImpulse` ("Kick"), kinematic body'ler için `moveTo(position, seconds)`, `remove`.
Hepsi `all` türlerini kullanır. Bir world bir değişkende yaşar, böylece bir loop veya room'un tick'leri onu paylaşır; bir plugin'in çağrısı kendi world'ünü oluşturur.

#### `physics` (sabit liste, özel)
`physicsNodes(3)`, `physicsNodes(2)`, ardından "Physics" kategorisinde üç pure düğüm: `hit.body` (`(hit and hit.body)`), `hit.point`, `hit.normal`. `and`, nil bir hit'e karşı koruma sağlar.

#### `player`, `key`, `path`, `file`, `result` (özel yardımcılar)
Ortak pinler: `player` (string), `key` (string), `path` (string), `file` (string, id `id`, etiket File). `result(type = "any", label = "Result")`, id'si `result` olan tek pinli bir çıkış listesi döndürür. Not: modül düzeyindeki `key` bir pindir; `EventCode`'un `key` fonksiyonu değildir. `player` ve `key` ayrıca `services` ve `room` içinde yeniden kullanılır.

#### `mailParams(values)` (fonksiyon, dışa aktarılır)
Bir Send mail düğümünün kullandığı şablonun parametreleri. Gizli `params` alanını okur, virgüllerden böler ve yalnızca `^[a-z][a-z0-9_]{0,39}$` ile eşleşen adları tutar. Her biri düğümün bir girişi olur. `import.ts` de bunu kullanır.

#### `reserved` (sabit, özel)
Luau'nun kendi sözcükleri. Adı `end` gibi bir sözcük olan parametre koda `["end"] = ...` olarak, diğerleri `name = ...` olarak yazılır.

#### `mail` (sabit, özel)
"Send mail" düğümü: türü `mail.send`, kategorisi Mail, tüm türlerde kullanılır, şekli `statement`. Pinleri şablondan geldiği için elle yazılmıştır:
- alanlar: `template` (select), `from` (select, boş olan kodları gönderen adrestir) ve parametre adlarını tutan gizli `params`. Editör iki listeyi de oyunun şablonları ve bağlı adresleriyle doldurur.
- girişler: `run`, `player`, her parametre için any türünde bir `param_<ad>`, isteğe bağlı `language` "Language" (şablonun dillerinden biri, seçilmezse ilk dili) ve isteğe bağlı `key` "Only once". Çıkışlar: `next` ve `result` "Sent" (boolean).
- kod: `ansekai.mail.send(player, { from = "...", template = "...", language = ..., params = { ... }, key = ... })`. `from` ve `language` boşsa, `params` şablonun parametresi yoksa, `key` ise değeri yoksa yazılmaz. Bağlı olmayan player ya da parametre `""` olur.
Düğüm e-postanın metnini tutmaz: bir şablonun adını verir, parametrelerin değerleri de tellerden gelir.

#### `services` (sabit liste, özel)
API düğümleri (tüm türler):
- Player Data: `data.get`, `data.list`, `data.set` (isteğe bağlı `version`; version verilirse anahtar değişmişse başarısız olur, version 0 yalnızca oluşturur), `data.delete`, `data.increment` (isteğe bağlı `amount`).
- Realtime (tüm oyunun paylaştığı veri): `realtime.get`, `realtime.list` (isteğe bağlı path), `realtime.set` (çalışma iyi bittiğinde istemciler duyar), `realtime.delete`.
- Files: `storage.info`, `storage.list` (isteğe bağlı player), `storage.read` (en fazla 1 MB), `storage.url` (bir saatlik ya da verilen saniyelik bağlantı), `storage.delete`.
- Cache: `cache.get`, `cache.set` (elle yazılmıştır: `ansekai.cache.set(key, value)` artı yalnızca bir ttl bağlıysa `, { ttl = n }`; bağlı olmayan key `""` olur), `cache.delete`, `cache.increment`.
- Rooms: `rooms.create` (template, isteğe bağlı options, bir room id verir), `rooms.add` (room açık değilse false), `rooms.close`, `rooms.list`.
- Mail: `mail.send`, yukarıdaki `mail` düğümü.
Her biri `ansekai.<group>.<name>` çağırır. Tam dönüş anlamı her `info` metnindedir.

#### `room` (sabit liste, özel)
Yalnızca room'lara ait düğümler:
- pure: `room.id` (`ansekai.room.id`), `room.data` (`ansekai.room.data`).
- API: `room.players`, `room.send`, `room.broadcast`, `room.kick`, `room.close`, `room.time`, `room.ping`, `room.sync.position`, `room.sync.objects` (senkronize edilen nesneler, bkz. fizik senkronizasyonu özelliği; (belirsiz: sync bu dosyanın dışında tanımlı)), `room.state.get/set/delete` (her oyuncunun gördüğü durum; yalnızca değişiklikler gönderilir), `history.record`, `history.forget`, `history.raycast`, `history.raycast2d` (hile önleme: şekiller tick başına kaydedilir ve ışın, oyuncunun gördüğü andaki duruma göre atılır).

#### `nodeDefs` (sabit, dışa aktarılır)
Tüm listeler şu sırayla birleştirilir: events, flow, variables, values, math, logic, texts, tables, physics, services, room. Son bir `map`, "This room" kategorisindeki her düğümü, bir yardımcı `all` demiş olsa bile `kinds: ["room"]`'a zorlar (örneğin pure `room.id` `all` ile oluşturulmuştu). Palet sırası bu sırayı izler.

#### `nodeDef` (sabit, dışa aktarılır)
`type`'tan `NodeDef`'e bir `Map`, `nodeDefs`'ten oluşturulur. Derleme, içe aktarma, yerleşim ve arayüz tarafından kullanılan hızlı arama. Yinelenen bir `type`, map'te önceki olanın üzerine sessizce yazar.

#### `defaultValues(def)` (fonksiyon, dışa aktarılır)
Bir düğüm için `field id -> default` nesnesi döndürür, böylece yeni bir düğüm dokunulmadan çalışır. Çağıranlar: `compile.ts` (kaydedilmiş değerlerin altına birleştirilir), `import.ts`, bir düğüm eklerken `kumi-area.tsx` ve `script-area.tsx`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `all` | plugin, loop, room | varsayılan türler |
| `hooks` | `player.registered`, `player.signed_in`, `player.verified` | bir plugin'in dinleyebileceği hook'lar |
| e-posta parametresinin adı | `^[a-z][a-z0-9_]{0,39}$` | `mailParams` diğer bütün adları atar |
| sequence çıkışları | 2 ile 8 | `count` alanının sıkıştırması |
| job saniyesi | en az 1, boşsa 60 | `Math.max(1, Number(seconds) \|\| 60)` |
| `missing` | `table.freeze({})` | bağlı olmayan world veya body yerine geçen değer |
| `motion` seçenekleri | dynamic, static, kinematic | body hareket türü |
| `rpc` varsayılan adı | `myCall` | |
| `job` varsayılan adı / saniyesi | `myTimer` / 60 | |
| `makeTable` varsayılan anahtarları | `name, score` | |
| `random` varsayılanları | 1 ve 100 | min/max bağlı değilken |
| `fail` varsayılan kodu | `"failed"` | bağlı değilken |
| storage okuma sınırı | 1 MB (yalnızca info metni) | düğüm yardımında belgelenmiş, burada uygulanmıyor |

## Dikkat edilmesi gerekenler

- `type` metinleri kaydedilmiş grafiklerde saklanır ve `import.ts` tarafından eşleştirilir. Birini yeniden adlandırmak veya kaldırmak eski grafikleri bozar.
- Bağlı olmayan bir giriş Luau'daki `nil` sözcüğüne (ya da belirtilen bir varsayılana) dönüşür. Düğüm kod fonksiyonları asla bir girişin var olduğunu varsaymamalıdır.
- "This room" kategorisindeki düğümler, `nodeDefs`'in son adımında yalnızca room'a zorlanır; bunlar için verdiğiniz `kinds`'a güvenmeyin.
- `import.ts`, şablonları oluşturmak için, `mail.send` gibi elle ele aldığı birkaçı dışında, her `pure` ve `statement` düğümünü sahte girişler ve varsayılanlarla çalıştırır, sonra Luau metnini eşleştirir. Bu yüzden `expression`/`call` çıktınız ayrıştırılabilir Luau olmalı ve tutarlı biçimde şekillenmelidir, yoksa içe aktarma onu tanımaz.
- `shape: "flow"` düğümlerinin burada kod fonksiyonu yoktur; bir tane eklerseniz `compile.ts`'in onu yazmayı öğrenmesi gerekir.
- `event.key` benzersizliği belirler: aynı anahtara sahip iki olay çakışır. Ayırt edici alanı ekleyin (`rpc:<name>` gibi).
- `inputs(values)` / `outputs(values)` alan değerlerinin fonksiyonlarıdır; pinler görünüp kaybolabilir (Sequence, Make table, başka bir şablon seçilince Send mail). Kaybolan bir pine giden kenarlar geçersiz olur.
- `luauString`, kontrol karakterlerini her zaman üç haneli onluk kaçışlarla yazar (girişine bakın).
- Info metinleri kullanıcılara gösterilir ve aranır; dürüst tutun. Job metni "en fazla 60 saniye" der ama kod bunu sınırlamaz.
- Düğüm listesini gerçek sandbox API'siyle uyumlu tutun. Var olmayan bir fonksiyon için yazılan düğüm derlenir ama çalışma zamanında başarısız olur.

## Nasıl değiştirilir

1. **Yeni bir API çağrı düğümü ekleyin** (örneğin `ansekai.data.exists`): `nodes.ts` içindeki `services` listesine `api("data.exists", "Exists", "Player Data", all, "info text", "ansekai.data.exists", [player, key], result("boolean", "Result"))` satırını ekleyin. Girişler sırayla argümanlardır. `compile.test.ts`'e bir test ekleyin. Bir CHANGELOG satırı ekleyin.
2. **Bir math veya text yardımcısı ekleyin**: `math` veya `texts` içinde `library(type, title, category, info, "math.sign", [pin("value","Value","number")], pin("result","","number"))` kullanın. Bir operatör için bir simgeyle `binary(...)` kullanın.
3. **Yeni bir olay ekleyin**: `events` içine `head`, `tail`, `outputs` ve benzersiz bir `key` ile `event(...)` ekleyin. Bir room olayı için `roomEvent(name, title, info, outputs, parameters)` kullanın. Sonra içe aktarılan Luau'nun ona geri eşlenmesi için `import.ts`'i (`eventShapes`) kontrol edin.
4. **Bir hook ekleyin**: adı dışa aktarılan `hooks` dizisine ekleyin; "On hook" select'i ve içe aktarıcı bunu alır.
5. **Yeni bir kategori ekleyin**: metni buradaki `Category` türüne ekleyin, ardından `kumi-area.tsx` içine rengini (`categoryColors`) ekleyin ve listeyi istediğiniz sırada `nodeDefs` yayılımına (spread) koyun.
6. **Bir fizik düğümü ekleyin**: `physicsNodes` içine, world veya body üzerindeki Luau metot adıyla bir `method(...)` ya da `reading(...)` satırı ekleyin. Böylece hem 3D hem 2D için var olur (boyuta göre farklıysa `turn` dallarına koyun).
