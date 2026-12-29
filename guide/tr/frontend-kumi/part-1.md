# frontend-kumi — bölüm 1: graf modeli, derleyici, içe aktarıcı, yerleşim, Luau okuyucusu ve testleri

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Oyun geliştiricileri bunun için sunucu kodunu Luau ile (Lua'nın küçük ve hızlı bir lehçesi) yazar. Bu kod sunucuda bir **plugin** (istemcinin çağırdığı bir RPC, bir hook, zamanlanmış bir iş), bir **loop** (oyunun her tick'inde çalışan kod) ya da bir **room** (tek bir maçın kodu: katılma, ayrılma, mesaj, tick) olarak çalışır. **Kumi**, bu kodu yazmanın görsel yoludur: panelde kutular (node) ve teller çizilir, panel çizimi Luau'ya çevirir. Sunucu çizimi hiç görmez. Yalnızca Luau metnini çalıştırır. **main** merkezi sunucudur, **node** bölgesel sunuculardan biridir, panel ise `Ansekai/frontend` içindeki web arayüzüdür (frontend).

Bu bölüm, Kumi'nin frontend içindeki "motorudur", klasörü `Ansekai/frontend/src/lib/kumi`. Beş işi vardır:

1. `graph.ts` bir grafın ne olduğunu (node'lar, edge'ler, değişkenler) tanımlar ve sunucudan gelen grafı güvenli şekilde okur.
2. `compile.ts` bir grafı Luau metnine çevirir ve hangi satırı hangi node'un yazdığını hatırlar; böylece sunucudan gelen bir hata doğru node üzerinde gösterilebilir.
3. `luau.ts` Luau metnini küçük bir sözdizimi ağacına (syntax tree) okur (tokenizer artı parser). Yalnızca Kumi'nin çizebildiği Luau kısmını okur.
4. `import.ts` ters yönde çalışır: elle yazılmış Luau'yu, derleyicinin kullandığı aynı node kataloğunu kullanarak bir grafa çevirir.
5. `layout.ts` node'ları düzenli satırlara ve sütunlara yerleştirir ("tidy").

Node kataloğunun kendisi (`nodes.ts`: `nodeDef`, `nodeDefs`, `defaultValues`, `luauString`, `hooks`, `NodeDef` ve `Pin` tipleri) bu bölümde yoktur. Modülün diğer bölümünde anlatılır. Buradaki her şey onu yalnızca kullanır.

`compile.test.ts`, `import.test.ts` ve `layout.test.ts` test dosyaları `node --test src/lib/kumi/*.test.ts` ile çalıştırılır (`Ansekai/frontend/package.json` içindeki `test` script'inin bir parçası).

Aşağıda sık kullanılan iki kavram var. **Beyaz tel (white wire)** bir "exec" telidir: neyin neyden sonra çalışacağını söyler. **Renkli tel (colored wire)** bir değer taşır (sayı, metin, tablo...). Bir node'un **pin**'leri vardır: girişler solda, çıkışlar sağda. Beyaz pini olan node sırayla "çalışır". Yalnızca değer pinleri olan node "saf"tır (pure): sadece bir ifadedir (expression) ve onu kullanan satırın içine yazılır.

## Baştan sona nasıl çalışır

Grafı kaydetme (derleme yönü):

```
panel (kumi-area.tsx)
   |  compile(graph, kind)
   v
 compile.ts
   1. her teli kontrol et (uyuyor mu? exec çıkışı başına bir beyaz tel mi?)
   2. her node'u kontrol et (tip biliniyor mu? bu kind içinde izinli mi?)
   3. değişkenleri ve local'leri adlandır
   4. her event için (yukarıdan aşağı sıralı): head, local'ler, chain(...), tail yaz
   5. hiçbir event'in ulaşmadığı node'lara, "needs On tick" ve "no event" durumlarına bak
   v
 { source, lines, problems }
   source   = Luau metni
   lines[i] = i+1. satırı yazan node'un id'si
   problems = node'lar üzerinde gösterilen { node, message } listesi
```

Sunucu kodu çalıştırıp hata verdiğinde, hata metninde `:LINE:` bulunur. `nodeOfError(compiled, error)` bu numarayı okuyup node id'sini döndürür; böylece panel o node'u vurgulayabilir.

Luau kodunu graf olarak açma (içe aktarma yönü):

```
script-area.tsx  -> importCode(source, kind)
   v
 luau.ts parse(source)   -> Stmt[]  (ya da satır bilgisiyle LuauError)
   v
 Importer.run(top)
   üst seviye: local = değişken, call = event
   drawEvent -> block -> statement -> value -> fromTemplate -> feed
   v
 tidy(graph)  (layout.ts)
   v
 { graph }  ya da  { error, line }
```

İçe aktarma şu yüzden çalışır: katalogdaki her statement/pure node hangi Luau'yu yazdığını kendisi söyler. İçe aktarıcı bu Luau'yu `__in_value` gibi işaretlerle (marker) bir kez yazar, bir ağaca (bir "template") ayrıştırır ve sonra gerçek kodu bu template'lerle eşleştirir ("unify").

Kayıtlı bir grafı açma: üç editör (`plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx`) sunucunun verdiği değer üzerinde `readGraph(value)` çağırır.

## Dosyalar

### `Ansekai/frontend/src/lib/kumi/graph.ts` — grafın veri şekilleri

Yalnızca tipler, bir yapıcı (constructor) ve bir okuyucu var. Buradaki hiçbir dosyanın durumu (state) yoktur. Graf düz JSON'dur, bu yüzden olduğu gibi saklanabilir.

#### `KumiKind`
`"plugin" | "loop" | "room"`. Kumi kodunun yaşayabileceği üç yer. Her node tipi hangi kind'larda izinli olduğunu söyler. `compile`, `importCode` ve editörler kullanır.

#### `PinType`
Bir pinin tipleri: `exec` (beyaz tel), `any`, `number`, `string`, `boolean`, `table`, `vector`, `world`, `body`, `world2d`, `body2d`. `world`/`body` 3D fizik dünyası ve gövdesi, `world2d`/`body2d` 2D olanlardır; bilerek ayrı tutulur, böylece bir 2D gövde hiçbir zaman 3D node'a girmez. Kurallar için compile.ts içindeki `fits` fonksiyonuna bakın.

#### `Value`
`string | number | boolean | null`. Bir node ayarının ya da bağlanmamış bir girişin tutabileceği değer.

#### `GraphNode`
`{ id, type, x, y, values? }`. `type` katalogdaki bir anahtardır, `x`/`y` editördeki konumdur, `values` node'un ayarları ile kimsenin bağlamadığı girişlerin sabitleridir.

#### `GraphEdge`
`{ id, from, out, to, in }`. `from` node'unun `out` pininden `to` node'unun `in` pinine giden bir tel. Nesneler değil, node id'leri ve pin id'leri.

#### `Variable`
`{ id, name, type, initial }`. Graf düzeyinde bir değişken. `type`, `exec` dışındaki herhangi bir `PinType` olabilir. Üretilen Luau'da dosyanın başında bir `local` olur, böylece loop'lar ve room'lar değerini tick'ler arasında korur.

#### `Graph`
`{ version: 1, nodes, edges, variables }`. `version` her zaman 1'dir.

#### `emptyGraph()`
Yeni bir boş graf döndürür. Henüz hiçbir şey yokken `script-area.tsx` ve `kumi-area.tsx` tarafından çağrılır.

#### `readGraph(value: unknown): Graph | null`
Sunucunun gönderdiği her şeyi alır. Nesne değilse `null` döndürür. Aksi halde yalnızca string `id` ve `type` taşıyan node'ları, string `from` ve `to` taşıyan edge'leri, string `id` ve `name` taşıyan değişkenleri tutar; gerisini hata vermek yerine atar. `x` ve `y`'yi sayıya zorlar (kötü değer 0 olur) ve her zaman `version: 1` yanıtlar. Edge pinleri (`out`, `in`) burada kontrol edilmez, olmayan bir pine işaret eden teli `compile` bildirir. `plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx` tarafından çağrılır.

### `Ansekai/frontend/src/lib/kumi/compile.ts` — graftan Luau'ya

Derleyici. "Bir insanın yazmış olacağı gibi okunan" kod yazar. Çalışan node'ların (statement) değerleri, kendi event'lerinin başında bildirilen local'lerde saklanır; böylece o event'in sonraki her node'u onları okuyabilir. Saf (pure) node'lar satır içi ifade olarak yazılır.

#### `Problem`
`{ node: string | null, message }`. Derleme sırasında bulunan bir hata. `node` işaretlenecek node id'sidir, tüm grafı ilgilendiren bir hata için `null`.

#### `Compiled`
`{ source, lines, problems }`. `lines[i]`, `i + 1`. satırın node'udur (header, değişkenler, boş satırlar için `null`).

#### `Scope` (özel tip)
`{ event, def, ran }`. Yazılmakta olan event, onun katalog girdisi ve bu event'in çalıştırdığı node id'lerinin kümesi.

#### `header` (özel sabit)
Her çıktının ilk satırı: "Made by Kumi from a graph, change the graph instead: this code is written again on every save" diyen bir yorum.

#### `pinsOf(node)`
Node tipini katalogda arar. Tip bilinmiyorsa `null` döndürür. Aksi halde tipin varsayılan değerlerini node'un kendi `values` değerleriyle birleştirir ve tipten güncel girişlerini ve çıkışlarını ister (bunlar değerlere bağlı olabilir; örneğin Sequence node'unda `count` ayarı, Make table'da `keys` var). `{ def, inputs, outputs, values }` yanıtlar. Dışa aktarılmıştır (exported); compile, layout, import ve `kumi-area.tsx` kullanır.

#### `fits(from, to)`
`from` tipindeki bir çıkıştan `to` tipindeki bir girişe tel çekilebilir mi? İkisinden biri `exec` ise ikisi de `exec` olmalıdır. Aksi halde tipler eşit olmalı ya da biri `any` olmalıdır. `compile` tarafından, kullanıcı tel sürüklerken editör tarafından ve node seçmek için içe aktarıcı tarafından kullanılır.

#### `identifier(text, fallback)` (özel)
Güvenli bir Luau adı üretir: harf, rakam veya alt çizgi olmayan her karakter `_` olur, baştaki rakamın önüne `_` konur. Sonuç hâlâ geçerli bir ad değilse ya da ayrılmış bir sözcükse (`keywords` kümesi), fallback döndürülür.

#### `keywords` (özel sabit)
Luau'nun ayrılmış sözcükleri artı Kumi kodunun kendisinin kullandığı adlar: `ansekai`, `ctx`, `params`, `event`, `player`, `message`, `seconds`. Bunlar gibi adlandırılmış bir kullanıcı değişkeni yeniden adlandırılır, böylece onları gölgeleyemez. Not: sabit `identifier`'dan sonra bildirilmiştir ama yalnızca `identifier` çalışırken okunur, bu yüzden çalışır.

#### `literal(value, type)` (özel)
Bir sabiti Luau olarak yazar. Hiçbir şey yoksa (null, undefined veya `string` olmayan tip için boş metin) `undefined` döndürür. `string` pininde boş metin `""` verir. `number`, sonlu (finite) ise `String(Number(value))` olur, değilse `undefined`. `boolean`, değer `true` ya da `"true"` metni ise `true`, değilse `false` olur. `string` ve `any`, `luauString` aracılığıyla tırnaklı, kaçışlı (escaped) bir Luau metni olur (bu pinlerdeki sayılar ve boolean'lar çıplak yazılır). Diğer tipler (`table`, `vector`...) sabit olamaz: `undefined`.

#### `compile(graph, kind): Compiled`
Ana fonksiyon. Adımlar sırayla:

1. **Tel kontrolü.** Her edge için iki pini de arar. Bir node ya da pin yoksa ya da tipler `fit` etmiyorsa, hedef node üzerinde "A wire here doesn't fit its pins" bildirir ve teli atlar. Beyaz tel için bir çıkışın yalnızca bir teli olabilir: ikincisi "A white output can go to one node only, use Sequence for more" bildirir. Kabul edilen beyaz teller `wireIn` içine `fromNode:outPin` altında girer ve `execIn` her node'a gelen beyaz telleri sayar. Bir değer teli `wireIn` içine `toNode:inPin` altında girer (bir girişin bir teli olur, sonraki edge öncekinin yerini alır).
2. **Node kontrolü.** Bilinmeyen tip: "Kumi doesn't know the node X". Bu kind'da izinli olmayan tip: "X isn't there in a plugin" (ya da loop, room).
3. **Adlar.** `localName(node, pin)`, `identifier` ile temizlenmiş pin id'si artı node'un `graph.nodes` içindeki 1 tabanlı konumudur, örneğin `result3`. Değişkenlerin adları `identifier`'dan gelir; ad bir local adıyla ya da başka bir değişkenle çakıştığı sürece `_` eklenir.
4. **Event'ler.** Şekli (shape) `event` olan ve bu kind'da izinli node'lar `y`'ye sonra `x`'e göre sıralanır (editörde yukarıdan aşağıya sıra, dosyadaki sırayı belirler). Her event için: (katalogdan gelen) `key` benzersiz olmalı, aksi halde "X is there twice" bildirilir ve ikincisi atlanır. `rpc` ve `job` için `name`, `^[A-Za-z_][\w.-]*$` ile eşleşmeli, aksi halde "Use letters, digits, _ - and . in the name". Sonra boş bir satır, event başı (`code.head`), bu event'in çalıştırdığı her event-olmayan node'un local'leri (`local a, b, c` ile bildirilir, satır başına 20 ad, çünkü Luau bir fonksiyonda yaklaşık 200 local'e izin verir), `chain`'den gelen gövde ve event sonu (`code.tail`) yazılır.
5. **Kalan kontroller.** Event olmayan, pure olmayan ve hiçbir event'in ulaşmadığı bir node "No event reaches this node" (içine beyaz tel giriyorsa) ya da "Connect a white wire into this node so it runs" (girmiyorsa) alır. `loop` için `tick` anahtarlı bir event bulunmalı: "A loop needs On tick". Hiç event yoksa: "Add an event like On call to start" (plugin) ya da "Add an event like On tick to start".

Kaynağı sonunda satır sonu ile döndürür. Yan etki: yok, saftır. `kumi-area.tsx` (canlı, her değişiklikte) ve `script-area.tsx` tarafından ve testlerde çağrılır.

`compile` içindeki yardımcılar:

- `problem(node, message)`: aynı node ve mesaj zaten yoksa bir problem ekler.
- `emit(depth, text, node)`: bir satır ekler, her derinlik için 2 boşlukla girintiler ve sahibi olan node'u kaydeder. `lines`'ı `source` ile hizalı tutan budur.
- `localName(node, pin)`: yukarıya bakın.
- `ranBy(event)`: event'ten başlayarak beyaz telleri gezer ve çalıştırdığı her node'u toplar (bir küme). İki kez ulaşılan node bir kez ziyaret edilir.
- `ranOf(event)`: `ranBy`'ı event id'si başına önbelleğe (cache) alır.
- `inputOf(scope, node, input, values, visiting)`: bir veri girişinin Luau ifadesi. Tel yoksa: `literal`'dan gelen sabit ya da `undefined`. Tel varsa: kaynağın `outputOf`'u.
- `outputOf(scope, id, out, visiting)`: bir çıkış pininin ifadesi. Kurallar: event node çıkışları yalnızca o aynı event içinde geçerlidir ("A value of an event can only be used in that event", sonuç `nil`); katalog event çıkışının Luau metnini verir (`def.event.outputs`). `getVariable` değişken adını verir, ya da "Choose a variable". Bir **pure** node `def.expression` ile satır içi yazılır; `visiting`, pure node'lardan oluşan bir döngüye karşı korur ("These values go round in a circle"); değeri olmayan zorunlu bir giriş "<label> needs a value" bildirir (`any` tipindeki ve isteğe bağlı girişlerin boş olmasına izin verilir). Çalışan bir node: değeri kendi local'idir, ama yalnızca bu event o node'u çalıştırıyorsa, aksi halde "This value is read in an event that never runs this node".
- `argsOf(scope, node, inputs, values)`: bir node'un exec olmayan her girişinin ifadesi, "needs a value" kontrolüyle birlikte.
- `chain(scope, from, out, depth, path)`: bir beyaz çıkışı izleyen her şeyi yazar. Hiçbir şey bağlı değilse sessizce durur. İçine birden çok beyaz tel giren bir node, ona ulaşan her yolda bir kez yazılır (kod paylaşılmaz, tekrarlanır). Beyaz tel döngüsünü reddeder (`path` bu yoldaki node'ların listesidir): "The white wires go round in a circle, use For each or For range to repeat", ve 60'tan derin iç içe geçmeyi de: "The graph is nested too deep". Elle yazdığı özel node'lar:
  - `branch`: `if COND then`, `true` yolu, sonra `else` ve `false` yolu (yalnızca false çıkışında tel varsa), sonra `end`. Koşul boşsa varsayılanı `false`'tur.
  - `sequence`: çıkışlarının her birini aynı derinlikte art arda yazar.
  - `forEach`: `for key, value in pairs(TABLE) do`, sonra bunları node'un `key<N>`, `value<N>` local'lerine kopyalar, `body` yolu, `end`, ardından `done` yolu.
  - `forRange`: `for index = FIRST, LAST[, STEP] do` (first ve last varsayılan olarak `1`), `index<N>` local'ine kopyalar, gövde, `end`, sonra `done`.
  - `return`: `do return VALUE end` ya da `do return end` yazar. `do ... end` oradadır çünkü Luau `return`'ün bir bloğun son statement'ı olmasını ister. Ardından hiçbir şey gelmez.
  - `setVariable`: `name = VALUE` yazar ve değeri node'un kendi `value<N>` local'ine de kopyalar; hiçbiri seçilmediyse "Choose a variable". Sonra `next` üzerinden devam eder.
  - Diğer her node'un şekli `statement` olmalı ve bir `call`'ı bulunmalı, aksi halde "X can't be on a white wire". Satırı, `call` ya da bir değer çıkışı varsa `local = call` olur. `(` ile başlayan bir satır `do ... end` içine sarılır, böylece Luau onu bir önceki satırın çağrısı olarak okuyamaz. Sonra `next` üzerinden devam eder.

#### `nodeOfError(compiled, error): string | null`
Bir Luau hata metnindeki (`[string "x"]:12: attempt to ...` gibi) ilk `:NUMBER:` değerini bulur ve `compiled.lines` içindeki o satırın node'unu döndürür; numara yoksa ya da satırın node'u yoksa `null`. `kumi-area.tsx` kullanır.

### `Ansekai/frontend/src/lib/kumi/layout.ts` — "tidy" düğmesi

Node'ları, hiçbiri diğerinin üstünde durmayacak ve her tel soldan sağa gidecek şekilde taşır. Her event bir satır başlatır. Sonra çalışan şey bir sütun sağa gider. İkinci bir beyaz çıkış (False, Done, bir Sequence'in sonraki çıkışları) altta yeni bir satır başlatır. Bir node'un değerlerini okuduğu node'lar, satırın beyaz tellerinin altında, onun soluna şeritler (lane) halinde dizilir.

#### `Size`
`{ width, height }`.

#### `columnGap`, `rowGap`, `stackGap` (özel sabitler)
80, 60 ve 24: sütunlar arası, satırlar arası ve üst üste dizilen değer node'ları arası boşluk.

#### `guessSize(graph, id): Size`
Editör bir node'u henüz çizmediğinde boyutunun ne olacağı. Bilinmeyen node: 200x80. Katalog girdisinde `symbol` bulunan node (küçük, yuvarlağımsı bir node): 170x76. Aksi halde genişlik 230 ve yükseklik `44 + rows*36 + fields*50`, burada rows giriş ve çıkış sayısının büyüğü, fields ise ayar sayısıdır. `tidy`'nin varsayılan `sizeOf`'u olarak ve yerleşim testlerinde kullanılır. Editör `tidy`'ye bunun yerine gerçek ölçülmüş boyutları verebilir.

#### `tidy(graph, sizeOf = guessSize): Graph`
Taşınmış node'larla yeni bir graf döndürür (edge'ler ve değişkenler aynı kalır). Girdiyi değiştirmez. Adımlar:

1. `isExec(id)`: bir node bilinen ve pure olmayan ise "exec"tir. `execOut(id)`: bir node'dan çıkan beyaz edge'ler, node'un exec çıkış pinlerinin sırasına göre sıralı.
2. **Çalışan node'ları yerleştir.** `walk(id, column, row)` bir node'u bir sütun ve satıra koyar, sonra beyaz edge'lerini gezer: ilki aynı satırda bir sütun sağa gider, diğerleri yeni bir satır alır (`rows++`). Event'ler (y'ye sonra x'e göre sıralı) her biri yeni bir satırda 0. sütundan başlar. Sonra hiçbir event'in ulaşmadığı her exec node altta kendi satırını alır.
3. **Değer yığınları.** `claim(owner, id, depth)` bir node'a giren edge'ler üzerinde geriye doğru gider. Onu besleyen (henüz kimseye ait olmayan) her pure node, sahibin yığınına o derinlikte konur ve arama derinlik + 1 ile oradan devam eder. Paylaşılan bir değer node'unu ilk sahip (satır/sütun sırasına göre) kazanır. Kimsenin sahip olmadığı pure node'lar ("lonely") sonra yerleştirilir.
4. **Ölç.** Her sütun için: en geniş exec node ve şerit başına en geniş node. Her satır için: yüksekliği, exec node'un ya da `96 + yığın yüksekliği`nin en büyüğüdür (96 `under`'dır, böylece değerler beyaz telin girdiği pinin altından başlar).
5. **Konumlandır.** Sütun başlangıçları, şerit genişliklerini artı her biri için yarım sütun boşluğunu, exec genişliğini ve bir sütun boşluğunu toplar. Şeritler en derinden solda, exec node'un yanındaki en yakına doğru gider (`laneX`). Satırlar yükseklikleri ve `rowGap`'i toplar (`rowY`).
6. **Yalnız (lonely) değerler** her şeyin altında, soldan sağa bir sıraya konur.

`importCode` tarafından sonunda ve tidy eylemi için `kumi-area.tsx` tarafından çağrılır. Uç durum: boş bir graf çalışır (`Math.max(0, ...)` sütunları en az 1'de tutar).

### `Ansekai/frontend/src/lib/kumi/luau.ts` — bir Luau okuyucusu

Kumi'nin çizebildiği Luau kısmı için elle yazılmış küçük bir tokenizer ve özyinelemeli iniş (recursive descent) parser'ı. Hiçbir şey çalıştırmaz. Kumi'nin çizemediği bir Luau'ya rastlayınca satır numarasıyla bir `LuauError` fırlatır ve kullanıcının gördüğü mesaj budur. Yalnızca `import.ts` kullanır (`LuauError`, `parse`, `Expr`, `Stmt` içe aktarır).

#### `LuauError`
`Error`'ı genişletir. Salt okunur bir `line` alanı vardır. Mesaj `Line N: text` biçimindedir. `importCode` onu yakalar ve `{ error: message, line }` döndürür.

#### `Expr` (tip)
Bir ifadenin ağacı. Türler (`k`): `nil`, `bool`, `num`, `str`, `name`, `index` (`obj[key]`, ve `a.b` metin anahtarlı bir index'tir), `call`, `method` (`obj:name(args)`), `table` (isteğe bağlı anahtarlı alanlar), `bin` (ikili operatör), `un` (tekli: `not`, `#`, `-`), `ifexp` (`if a then b else c` ifadesi), `func` (params, body, line).

#### `Stmt` (tip)
Bir statement'ın ağacı. Türler: `local`, `assign`, `call`, `if` (`no` tarafı `null` ya da bir liste; bir `elseif`, `no` içinde bir `if`'tir), `fornum` (sayısal for), `forin`, `return`, `do`. Her biri `line` taşır.

#### `Token` (özel tip)
`{ t: name|num|str|op|eof, v, line, num? }`.

#### `keywords` ve `symbols` (özel sabitler)
`keywords`, Luau'nun ayrılmış sözcükleri kümesidir. `symbols`, tokenizer'ın bildiği operatör ve noktalama listesidir, en uzunlar önce (`...`, `..`, `==`, `~=`, `<=`, `>=`, `//`, `+=`, `-=`, `*=`, `/=`, `::`, `->`, sonra tek karakterler). Liste sırayla aranır, bu yüzden uzun olanlar kısalardan önce kalmalıdır. `|` ve `&` tokenize edilir (tip sözdizimi) ama parser'da kullanımı yoktur, bu yüzden "can't read" hatalarıyla sonlanır.

#### `tokens(source): Token[]`
Metni token'lara böler ve satırları sayar. Ayrıntılar:
- Yeni satır: line + 1. Diğer boşluklar atlanır.
- `--` yorumu: ardından uzun bir parantez (long bracket) geliyorsa (`--[[ ... ]]`, `--[==[ ... ]==]`) atlanır ve içindeki satır sonları sayılır; yoksa satır sonuna kadar sürer. Hiç bitmeyen uzun bir yorum "a long string or comment never ends" fırlatır.
- Adlar: `[A-Za-z_]\w*`.
- Sayılar: hex `0x..`, ikili `0b..`, üslü ondalıklar, ayırıcı olarak `_` kullanılabilir (çevirmeden önce kaldırılır). Bir sayı `.` ile başlayabilir.
- `"` ya da `'` içindeki metinler: kaçışlar `\n \t \r \\ \" \' \a \b \f \v \0` ve karakter kodu olarak `\ddd` (en fazla 3 hane); kaçışlanan diğer her karakter kendisini temsil eder. İçinde bir satır sonu "a string never ends" fırlatır. (Dosya sonundaki kapanmamış bir metin algılanmaz, döngü sadece biter: bunun kasıtlı olup olmadığı belirsiz.)
- Uzun metinler `[[ ... ]]` (ve `[=[`): ilk satır sonu atılır.
- Bir ters tırnak (backtick) "Kumi can't draw text with ` yet, use \" and Join" fırlatır (Join, metin birleştirme node'udur).
- `symbols` içinde olmayan her şey "Kumi can't read X" fırlatır.
- Bir `eof` token'ı ile biter.
- İç yardımcı `longBracket(start)`: `[=*[` ile eşleşir, kapanış `]=*]`'yi bulur, içindeki metni ve sonraki indeksi döndürür; uzun parantez değilse `null`.

#### `levels` (özel sabit)
İkili operatörler en gevşekten en sıkıya: `or`; `and`; karşılaştırmalar; `..` (sağa gruplama); `+ -`; `* / // %`. `^`, `unary` içinde ele alınır. `//` (tabana bölme, floor division) burada ayrıştırılır.

#### `parse(source): Stmt[]`
Tokenize eder, sonra tüm metni üst seviye statement listesine ayrıştırır. Parser'ın yerleştiremediği artık bir token dahil her sorunda `LuauError` fırlatır ("Kumi can't read X here"). İç fonksiyonlar:

- `peek`, `next`, `is`, `accept`, `expect`: olağan token yardımcıları. `expect`, "expected X here, found Y" fırlatır.
- `name(typed)`: anahtar sözcük olmayan bir ad okur. `typed` true ise, adın ardından gelen tip ek açıklaması (`x: number`) atlanır.
- `block(until)`: verilen sözcüklerden birine ya da sona kadar statement'lar. Bir statement'tan sonra `;`'ye izin verilir.
- `functionBody(line)`: parametreler ve `end`'e kadar gövde. `...` "Kumi can't draw a function of any number of values" fırlatır.
- `table()`: `{ a = 1, 2 }`. Anahtarlar düz ad olmalı; `[expr] = ...` "Kumi draws tables with plain names as keys, like { score = 1 }" fırlatır. Ayırıcılar `,` ya da `;`. Anahtarsız alanlar `key: null` ile tutulur (içe aktarıcı gerektiğinde onları sonra reddeder).
- `args()`: bir çağrının argümanları: çıplak bir metin (`f "x"`), çıplak bir tablo (`f { }`) ya da parantezli bir liste.
- `primary()`: bir ad ya da parantezli bir ifade, ardından herhangi bir `.name`, `[key]`, `:method(args)` ya da çağrı zinciri. (`is("[") && !(peek(1) is "[")` kontrolü, uzun bir metnin index olarak okunmasını engeller.)
- `simple()`: sayı, metin, `nil`, `true`, `false`, tablo, `function` (anonim), `if ... then ... else ...` ifadesi (yalnızca bir `else`: "Kumi draws if expressions with one else"), `...` (fırlatır) ya da `primary()`.
- `unary()`: `not`, `#`, `-` (bir sayı sabitinin önündeki eksi negatif bir sayıya katlanır). `^` tekliden daha sıkı bağlanır, bu yüzden `-2 ^ 2` aslında `-(2 ^ 2)`'dir ve sağa gruplanır.
- `level(index)`: `levels` üzerinde öncelik tırmanışı (precedence climbing).
- `expression()`: `level(0)`, sonra bir `:: Type` dönüşümü (cast) atlanır ve tip token'ı bırakılır.
- `list()`: virgülle ayrılmış ifadeler.
- `ifRest(line)`: koşul, `then`, blok; bir `elseif`, `no` içinde bir `if` olur; tek `end` hepsini kapatır.
- `statement()`: `while`, `repeat`, `goto`, `break`, `continue`'yu "Kumi can't draw X yet, use For range or For each" ile reddeder; `type X = ...`'i ("Kumi can't draw types") reddeder; `local function` ve `function`'ı ("Kumi can't draw functions of your own yet") reddeder; `local a, b = ...`; `if`; iki tür `for`; `return` (`end`, `;`, dosya sonu, `else`, `elseif` geliyorsa değer yok); `do ... end`; hedefleri `primary` ifadeler olan `a, b = ...` ataması; `a = a OP b` olarak yeniden yazılan `+= -= *= /=` bileşik atamaları; ve çıplak bir çağrı. Diğer her ifade statement'ı "this line does nothing Kumi can draw" fırlatır.

Bilerek desteklenmeyenler (her biri bir hata verir): `while`, `repeat`, `goto`, `break`, `continue`, kullanıcının kendi fonksiyonları, tipler, `...`, ters tırnaklı metinler, `[key] =` tablo anahtarları, bir if ifadesinde `elseif`.

### `Ansekai/frontend/src/lib/kumi/import.ts` — Luau'dan grafa

Kodu bir grafa çevirir. Sonuç: `{ graph }` ya da `{ error, line }`. Hata düz bir cümledir ve hangi satırda bir şeyin çizilemediğini söyler. Fikir şu: bir katalog node'unun yazdığı kod, kodu geri okumak için kalıptır (pattern).

#### `Imported` (tip)
`{ graph } | { error, line: number | null }`.

#### `Template` (özel tip)
`{ def, expr, size, optional, flags }`: bir node tipi, onun yazdığı kodun ağacı (işaretlerle), bu ağacın JSON uzunluğu (sıralamak için), isteğe bağlı girişlerin id'leri ve boolean ayarların id'leri.

#### `Val` (özel tip)
İçe aktarıcıdaki bir değer: ya mevcut bir node'un pini (`node`, `pin`, `type`) ya da bir sabit (`literal`, `type`).

#### `Cursor` (özel tip)
Beyaz telin şu an olduğu yer: bir node ve onun exec çıkış pini, ya da bir `return`'den sonra `null` (hiçbir şey ardından gelemez).

#### `Scope` (özel tip)
`names`, bir Lua local'ini `Val`'ine, ya da `"declared"`'e (henüz değeri olmayan bir local), ya da `"changed"`'e (bir branch içinde değiştirildi) eşler. `parent` ve bir if ya da loop gövdesi için `branch` bayrağı.

#### `EventContext` (özel tip)
Event node'u, onun katalog girdisi ve `renames`: kullanıcının parametre adlarının standart olanlara nasıl eşlendiği (örneğin `function(c, p)`, `c`'nin `ctx`, `p`'nin `params` olduğu anlamına gelir).

#### `gapX`, `gapY` (özel sabitler)
340 ve 260: içe aktarıcının ilk yerleştirme için kullandığı boşluklar. Son görünümü `tidy` verir.

#### `templates` (özel modül değişkeni) ve `size(expr)`
`templates`, `templatesOf`'un önbelleğidir (cache). `size`, bir ağacın JSON uzunluğudur ve template'leri sıralamak için kullanılır.

#### `templatesOf()`
İlk çağrıda önbelleği kurar. Şekli `pure` ya da `statement` olan her katalog node'u için metin ayarlarını `__field_<id>` işaretleriyle doldurur, boolean ayarları `true` yapar (`flags` içinde hatırlanır) ve her exec olmayan girişe `__in_<id>` işaretini verir. Sonra node'dan kodunu (`expression` ya da `call`) ister ve ayrıştırır (pure: `return CODE`). Ortaya çıkan ağaç template'tir. Atlanan tipler: `getVariable`, `setVariable`, `number`, `text`, `boolean`, `nil`, `makeTable`, `mail.send` (elle ele alınır) ve kodu tek bir ifade olmayan node'lar (Set field gibi), bunlar ayrıştırılamaz ve try/catch ile yok sayılır. Template'ler en büyük önce olacak şekilde sıralanır, böylece "Join", "To text"ten önce denenir. Yan etki: modül önbelleğini doldurur.

#### `mailTemplateOf(expr)`
Send mail node'unun template'i, tek bir çağrı için kurulur. O node'un girişleri kodunun adını verdiği parametrelerden gelir, bu yüzden önceden kurulmuş bir template onunla eşleşemez. İkinci argümanı tablo olan bir `mail.send` çağrısını alır: `template` sabit olmalı, `from` sabit olmalı ya da hiç olmamalı, `params` da adları anahtar olan bir tablo olmalı ya da hiç olmamalıdır. Bunlardan node'un ayarlarını yapar (`from`, `template` ve `params` içinde virgülle birleştirilmiş adlar), giriş işaretleriyle node'dan kodunu ister ve ayrıştırır. `language` ve `key` girişleri yalnızca kodda varsa bulunur. Sabit bir dil girişinin değeri olur, başka her dil bir tel. `{ template, values }` döndürür; başka her çağrı için ve `mailParams`'ın almadığı adlar için `null` döndürür.

#### `Binding` (özel tip) ve `same(a, b)`
`Binding`, bir eşleşmenin bulduklarını tutar: `inputs` (giriş id'sinden kod ağacına) ve `fields` (ayar id'sinden değere). `same`, iki ağacı JSON'a göre karşılaştırır.

#### `canMiss(template, expr, binding)`
Bir template'in bu kısmı kodda eksik olabilir mi? Evet: isteğe bağlı bir giriş ise, tüm üyeleri eksik olabilen bir tablo ise (eksik bulunan boolean ayarlar binding'de `false` yapılır) ya da bir metin ayarı işareti ise.

#### `unify(template, t, c, binding)`
Template ağacı `t`'yi kod ağacı `c` ile eşleştirir. Bir `__in_X` işareti herhangi bir koda bağlanır (iki kez bağlanırsa ikisi eşit olmalı). Bir `__field_X` işareti kodda bir metin ister ve metni bağlar. Aksi halde türler eşit olmalı ve çocuklar türlerine göre karşılaştırılır (sabitler eşit, adlar eşit, index/call/method/bin/un/ifexp özyinelemeli). Tablolar için, koddaki her alan template'te anahtarıyla bulunmalı; boolean ayarlar kodda `true`/`false` olarak yazılmalı; koddaki olmayan her template alanı eksik olabilmeli (boolean olanlar `false` olur). true ya da false döndürür. `func` ya da `index` uyumsuzluklarını eşleştirmez.

#### `unifyArgs(template, t, c, binding)`
Argüman listeleri için `unify` gibi: kodun template'ten daha az argümanı olabilir (gerisi eksik olabilmeli), asla daha fazlası olamaz.

#### `pathOf(expr, renames)`
`ctx.player` ya da bir adı, parametre yeniden adlandırmalarını uygulayarak noktalı `ctx.player` metnine çevirir. Başka her şey için `null` döndürür.

#### `literalType(value)`
`number`, `string`, `boolean` ya da `any` (null).

#### `eventShapes` (özel sabit)
Her event tipi için kanonik parametre adları: `rpc` (ctx, params), `hook` (ctx, event), `job` (yok), `start` (ctx), `tick` (ctx, seconds), `stop` (ctx), `room.join` (ctx, player), `room.leave` (ctx, player), `room.message` (ctx, player, message).

#### `Builder`
Yapılmakta olan listelerin sahibi küçük bir yardımcı.
- `add(type, x, y, values)`: `i<N>` id'li bir node yapar, katalog varsayılanlarını değerlerle birleştirir, listeye ekler.
- `node(id)`: bir node bulur (var olduğunu varsayar).
- `wire(from, out, to, input)`: `w<N>` id'li bir edge ekler. Sayaç node'larla paylaşılır.

#### `importCode(source, kind): Imported`
Herkese açık fonksiyon. Ayrıştırır, bir `Importer` çalıştırır ve sonuçta `tidy` çağırır. Bir `LuauError`, `{ error, line }` olur; başka her hata yeniden fırlatılır. `script-area.tsx` (ve testler) tarafından çağrılır.

#### `Importer`
Her içe aktarma için bir örnek. Alanlar: `Builder`, `variables` (addan `Variable`'a), `tables` (bir tablonun node id'sinden "zaten okundu mu"ya), geçerli `event`, `row`, `lanes` ve `kind`.

- `run(top)`: dosyanın üst seviyesi. Değeri olmayan ya da sabit olan bir `local` graf değişkeni olur (tip sabitten, null ise `any`). Hesaplanmış değeri olan bir `local` (örneğin `ansekai.physics.world()`) yalnızca loop'larda ve room'larda izinlidir: On start içinde yapılan bir değişken olur (atama statement'ları start event'inin başına konur, yoksa bir On start eklenir). Bir plugin'de "a plugin runs its top on every call, put this inside an event" fırlatır (bir plugin'in üst kodu her çağrıda çalışır). Üst seviyedeki bir çağrı bir event'tir (`eventOf`). Başka her şey: "Kumi draws the top of the code as variables and events only". Sonra önce On start event'leri çizilir (değerleri değişkenlere tip verir), sonra diğerleri ve graf döndürülür.
- `eventOf(expr, line)`: `ansekai.rpc("name", fn, { public = true })`, `ansekai.every("name", seconds, fn)` (job), katalog listesi `hooks` içindeki adlar için `ansekai.on("<hook>", fn)`, `ansekai.on("join"|"leave"|"message", fn)` (room event'leri) ve `ansekai.start/tick/stop(fn)` çağrılarını tanır. Fonksiyon argümanı olmayan bir çağrı "Kumi draws events like ansekai.rpc(...)" fırlatır, bilinmeyen biri "Kumi has no event for this call".
- `drawEvent(...)`: event node'unu ekler, parametre adlarını `renames` ile eşler, gövdeyi `block` ile çizer, sonra bir sonraki event altta olsun diye `row`'u kullanılan şeritler kadar aşağı kaydırır.
- `placeAfter(cursor, lane)`: sonraki node için ilk konum (cursor node'unun sağı, lane kadar aşağı indirilmiş).
- `append(type, cursor, line, values, lane)`: cursor'daki beyaz tele bir node ekler ve bağlar. `null` cursor ile "this line comes after a return and never runs" fırlatır.
- `lookup(scope, name)`: scope'lar boyunca yukarı çıkarak bir local bulur.
- `rebind(scope, name, value)`: mevcut bir local için yeni değer. Atama, local'in yaşadığı scope'un bir branch'i (if ya da loop gövdesi) içindeyse, dıştaki `"changed"` olarak işaretlenir ve branch'ten sonra okunması sonradan reddedilir. Böyle bir local yoksa false döndürür.
- `feed(value, node, pin, depth, index)`: bir girişe bir değer koyar. Pin tipine uyan bir sabit node'un `values`'ında saklanır; isteğe bağlı bir pindeki null atlanır; diğer sabitler bağlanan yardımcı bir node olur (`number`, `text`, `boolean`, `nil`); bir node değeri bağlanır.
- `fromTemplate(found, at, runs, cursor, scope, depth, line)`: eşleşen bir template'in node'unu kurar. Önce girişler yapılır (içlerindeki çağrılar beyaz telde bu node'dan önce çalışır). `runs` true ise beyaz telde bir node (`append`), false ise pure bir node. Sonra girişleri besler.
- `typeOf(expr, scope)`: düz bir adın bilinen tipi ya da `null`.
- `choose(list, expr, scope)`: `mail.send` çağrısı önce `mailTemplateOf`'un onun için kurduğu template ile denenir. Sonra unify eden ve girişleri bilinen tiplere uyan ilk template (en büyük önce). `{ template, binding }` ya da `null` döndürür (bir 2D gövde hiçbir zaman 3D node'a gitmez).
- `value(expr, scope, cursor, depth, line, at)`: bir ifadenin değeri. Deneme sırası: sabit; bir ad (local ya da bir `getVariable` node'u yapan graf değişkeni; "declared" "X is read before it gets a value" verir; "changed" "X got a new value inside an if or a loop... make X a variable with local at the top" verir; birden çok yerde okunan bir tablo local'i "X is a table that goes to more than one place..." verir); event'in bir değeri (`params` ya da `ctx.player` gibi, event çıkışlarıyla eşleştirilir; bilinmeyen düz bir ad "Kumi doesn't know X here" verir); adları anahtar olan bir tablo (Make table; anahtarsız bir liste: "Kumi draws tables with names as keys, a list starts empty and grows with Add to list"); bir pure template; bir Join node'u olarak `..`; bir statement template'i (yalnızca cursor varsa, çünkü telde çalışır; değer çıkışı yoksa "X gives no value"). Aksi halde "Kumi has no node for this part of the line".
- `block(body, start, scope, lane)`: her satır için `statement` çalıştırır ve cursor'ı aktarır.
- `statement(statement, start, scope, rest, lane)`: durumlar:
  - `local`: değerler scope içinde Val olur (bir local tablo `tables` içinde hatırlanır); değer yoksa `"declared"` demektir.
  - `assign`: bir local'e: `rebind`; bir graf değişkenine: bir `setVariable` node'u (`any` tipli bir değişken ilk değerin tipini alır); `a.b`/`a[k]`'ya: bir `setField` node'u; başka her şeye "Kumi can't give this a value". İkisi de olmayan bir ad: "X is no variable of the graph, make it with local at the top".
  - `call`: bir statement template'i ile eşleşmeli ("Kumi has no node for this call").
  - `return`: bir `return` node'u, cursor `null` olur. Ondan sonraki satırlar "never runs" fırlatır.
  - `do`: iç içe bir scope.
  - `if`: if'i satırlar izliyorsa, sonraki kod iki taraftan sonra çalışsın diye bir `sequence` node'u (count 2) eklenir; koşul yapılır, bir `branch` node'u eklenir, evet tarafı `true`'ya, else tarafı (elseif dahil) `false`'a gider.
  - `fornum`: bir `forRange` node'u, döngü değişkeni onun `index` çıkışıdır; cursor `done`'dan devam eder.
  - `forin`: bir `forEach` node'u; `pairs(t)`/`ipairs(t)`, `t` olarak açılır; birden fazla ifade "Kumi draws for each over one table" fırlatır; key ve value onun çıkışlarıdır. (`pairs`/`ipairs` farkı kaybolur: ikisi de For each olur, o da derleyicide `pairs`'tır.)
- `shiftDown(from, pin, rows)`: bir yan yolu (o pinden sonraki beyaz teller üzerindeki her şey) aşağı kaydırır, böylece yollar üst üste binmez. Yalnızca ilk kaba yerleşimdir, sonuncusunu `tidy` düzeltir.

#### `literalOf(expr)`
`nil` null verir, bool/num/str kendi değerini verir, başka her şey `undefined` (sabit değil).

### `Ansekai/frontend/src/lib/kumi/compile.test.ts` — derleyicinin testleri

`node --test` ile çalışır. `LUAU_COMPILE` ortam değişkeni `luau-compile` programını gösteriyorsa, derlenen her kaynak ayrıca bir geçici klasöre yazılır ve `--null` ile gerçek Luau derleyicisine verilir; sıfır olmayan bir çıkış kodu testi başarısız kılar. Klasör `after` içinde silinir. Değişken yoksa yalnızca metin kontrolleri çalışır.

Yardımcılar: `compile(...)` (gerçek `compile`'ı ve isteğe bağlı Luau kontrolünü sarar), `node(type, values, y)` (sayaç id'li bir node yapar), `wire(from, out, to, input)`, `graph(nodes, edges, variables)`.

Testler:
- "a call that reads data, adds to it and answers": rpc, data.get, add, data.set, return; üretilen çağrıları tam olarak ve dosyanın `end)` ile bittiğini kontrol eder.
- "every line knows its node, an error of Luau finds it": `nodeOfError` log node'unu bulur, satırsız metin için `null` verir.
- "a branch writes if and else, an empty false side writes no else".
- "for each and for range keep their values for later nodes" (room kind).
- "variables live at the top and keep their names": header, sonra `local score = 0`.
- "a table made inline can be changed after a call": `setField` ile `makeTable`, `rawset({ a = nil, b = nil }, "c", 3)` yazar.
- "text is escaped for Luau".
- "mistakes are reported on their nodes": yinelenen event, yalnız node, yanlış kind, kötü tel.
- "a value of one event can't be read in another".
- "a circle of white wires is refused instead of looping forever".
- "a loop without On tick is told what it needs".
- "Luau is checked when luau-compile is there": `LUAU_COMPILE` olmadan atlanan boş bir test (yalnızca atlama mesajını gösterir).
- "every node of the catalog makes code without throwing": desteklediği her kind için her katalog node'u adına küçük bir graf derler ve hiçbir şeyin fırlatmadığını doğrular. Derleyiciyi bozan yeni bir katalog node'unu yakalayan test budur.

### `Ansekai/frontend/src/lib/kumi/import.test.ts` — içe aktarıcının testleri

Aynı isteğe bağlı `LUAU_COMPILE` kontrolü. `shape(source)` yardımcısı, local adlarındaki sayıları (`result3`'ü `result#`'ye gibi) değiştirir, çünkü bunlar node sırasına bağlıdır. `drawn(source, kind)` yardımcısı: içe aktarır, çizildiğini doğrular, grafı derler, problem olmadığını doğrular, isteğe bağlı olarak Luau derleyicisini çalıştırır, sonra derlenen kodu yeniden içe aktarır ve aynı şekle (shape) derlendiğini doğrular (gidiş dönüş, round trip). Testler:
- "a call written by hand with locals, an if and a loop": bir if'ten sonraki satırlar için bir Sequence görünür ve loop, değişkene `index` ekler.
- "names of the function are its own, the event knows them": `function(c, p)`, `ctx, params` ile yeniden yazılır.
- "a loop with a world at the top keeps it in a variable and makes it in On start".
- "a room with every player and physics bodies".
- "code Kumi wrote comes back as the same code".
- "what Kumi can't draw names its line": bir durum tablosu (while, kullanıcının kendi fonksiyonu, bilinmeyen bir değişkene atama, return'den sonraki kod, event olmayan üst seviye kod, liste tabloları, bir plugin'de üst seviyede hesaplanmış değer, bir if içinde değişen, bir loop içinde değişen, iki yere gönderilen bir tablo); her biri beklenen satır ve mesaj kalıbıyla.
- "a value that changes in an if goes through a variable of the graph and keeps working".
- "a room checks a shot against the shapes of the moment the player saw": gecikme telafisi (lag compensation) node'ları `history.record`, `history.raycast`, `history.forget` çizilir. (History, oyuncuların geçmiş şekillerini tutan sunucu özelliğidir; böylece bir atış, atıcının gördüğüne göre kontrol edilebilir.)
- "a mail keeps its template and gets an input for each parameter": bir `player.verified` hook'undaki dört `ansekai.mail.send` çağrısı şablonları, göndericileri, dilleri ve parametre adlarıyla geri gelir ve aynı çağrıya derlenir. Biri dilini sabit olarak verir, biri de oyuncu verisinden okur. Node'un bilmediği seçenekler, örneğin `subject`, hatadır.

### `Ansekai/frontend/src/lib/kumi/layout.test.ts` — tidy testleri

`drawn` yardımcısı kodu içe aktarır ve başarı ister. `checkTidy(graph)`, hiçbir iki node kutusunun (boyutlar `guessSize`'dan) çakışmadığını ve her edge'in soldan sağa gittiğini (kaynağın sağ kenarı hedefin sol kenarını geçmez) doğrular. Testler: bir branch'li plugin, bir loop ve değerlerin değerleri; fizikli ve iki event'li bir room; ve "tidying a tidy graph moves nothing" (idempotent: `tidy(graph).nodes` node'lara derin eşittir).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `Graph.version` | 1 | Formatın tek sürümü; `readGraph` her zaman 1 yanıtlar |
| compile `header` | bir yorum satırı | Üretilen tüm kodun ilk satırı |
| `chain` içindeki iç içe geçme derinliği sınırı | 60 | Bundan derini: "The graph is nested too deep" |
| `local` satırı başına local sayısı | 20 | Çok sayıda local satırlara bölünür, Luau bir fonksiyonda yaklaşık 200'e izin verir |
| `keywords` (compile.ts) | Luau sözcükleri + ansekai, ctx, params, event, player, message, seconds | Bir değişkenin alamayacağı adlar |
| `columnGap` / `rowGap` / `stackGap` | 80 / 60 / 24 | `tidy` boşlukları |
| `tidy` içindeki `under` | 96 | Değer yığınlarının bir satırın üstünün altından başladığı yer |
| varsayılan node boyutu | bilinmeyen 200x80, symbol 170x76, 230 x (44 + rows*36 + fields*50) | `guessSize` |
| `gapX` / `gapY` (import.ts) | 340 / 260 | İçe aktarıcıdaki ilk yerleştirme boşlukları |
| `LUAU_COMPILE` ortam değişkeni | `luau-compile` yolu | Testlerin çıktıyı gerçek derleyiciyle kontrol etmesini sağlar |
| `npm test` | `node --test src/lib/*.test.ts src/lib/kumi/*.test.ts` | Testleri çalıştırır (`package.json` içinde) |

## Dikkat edilmesi gerekenler

- Üretilen kod her kayıtta yeniden yazılır. Header bunu söyler. Elle asla düzenlenmemelidir; grafı düzenleyin (ya da yeni bir graf yapan içe aktarma yolunu kullanın).
- `lines`, `source` ile aynı adımda kalmalıdır: satırları her zaman `emit` ile ekleyin, asla doğrudan `lines`'a push etmeyin, yoksa `nodeOfError` yanlış node'u gösterir.
- Bir beyaz çıkışın yalnızca bir teli olabilir. İkinci tel bir problemle atılır. Sequence node'unu kullanın.
- Çalışan bir node'un değeri yalnızca o node'u çalıştıran bir event'te okunabilir. Event çıkışları (`ctx`, `params`...) yalnızca kendi event'leri içinde okunabilir.
- Local adlarının içinde node'un `graph.nodes` içindeki konumu vardır (`result3`). Node'ların sırasını değiştirmek local'leri yeniden adlandırır. İçe aktarıcı testleri bu yüzden "shape" karşılaştırır.
- compile.ts içindeki `keywords`, üretilen kodun kullandığı adları (`ctx`, `params`, `seconds`...) tutar. Katalog kodunda yeni bir ayrılmış ad kullanmaya başlarsa, onu oraya ekleyin.
- Bir tel bir değer taşır. İçe aktarıcı, bir if ya da loop içinde değişen ve sonrasında okunan bir local'i, ayrıca iki yerde okunan bir tablo local'ini reddeder. İstediği çözüm: onu dosyanın başında `local` ile bir değişken yapmak.
- Plugin üst seviye kodu her çağrıda çalışır, bu yüzden hesaplanmış üst seviye local'ler plugin'lerde reddedilir. Loop'larda ve room'larda On start içine taşınırlar.
- `import.ts` içindeki template'ler, katalogun kendi `expression`/`call` fonksiyonlarından kurulur. Bir katalog node'u tek bir ifade olmayan kod yazıyorsa ya da giriş işaretleri farklı bir biçimde iki kez kullanılıyorsa, içe aktarıcı onu bulamaz. İçe aktarma ve derleme bir gidiş dönüş olarak korunmalıdır (testler bunu kontrol eder).
- Bir Send mail çağrısı yalnızca `template` ve `from` sabitse ve `params` adlarıyla yazılmış bir tabloysa çizilir. Değişkenden gelen bir tablo çizilemez.
- Template sırası önemlidir (en büyük önce). Kodu başka bir node'un kodunun bir parçası olan yeni bir node eşleşmeyi çalabilir ya da ondan çalınabilir.
- Parser sınırları bilerek konmuştur. `while`, `repeat`, `break`, `continue`, kullanıcının kendi fonksiyonları, tipler, ters tırnaklar, `...` ve `[k] = v` tablo anahtarları satır numaralı hatalardır.
- `luau.ts` `tokens`: `symbols` sırayla aranır. Daha uzun bir operatörü kısa parçalarından önce koyun.
- `tidy` değişkenleri ya da edge'leri taşımaz, yalnızca node'ları. Gerçek ölçülmüş `sizeOf` ile `tidy`, tahminden farklı olabilir; testler tahmini kullanır.
- `pairs` ve `ipairs` ikisi de For each olarak içe aktarılır ve For each `pairs` olarak derlenir.
- Belirsiz: dosyanın en sonunda (satır sonu olmadan) kapanmamış normal bir metin `tokens` tarafından bildirilmez.

## Nasıl değiştirilir

**Yeni bir problem mesajı türü eklemek.** `compile.ts` içinde, `compile` fonksiyonunun içinde, durumu algıladığınız yerde `problem(nodeId, "text")` çağırın. Problemler node ve metne göre tekilleştirilir. `compile.test.ts` içine `node`/`wire`/`graph` yardımcılarıyla bir test ekleyin ve `compiled.problems`'ı kontrol edin.

**Normal bir çağrı yazan yeni bir node eklemek.** Tanımını `nodes.ts` içine (bu modülün diğer bölümü) `statement` (ya da `pure`) şekli ve bir `call` (ya da `expression`) ile ekleyin. Derleyicinin başka bir şeye ihtiyacı yoktur ve `import.ts` içindeki `templatesOf` onu kendiliğinden alır, böylece o çağrıyı içeren elle yazılmış kod o node olarak çizilir. Testleri çalıştırın: "every node of the catalog makes code without throwing" ve gidiş dönüş testleri bir şey bozulursa size söyler. Yalnızca kendi akış kontrolü olan bir node (`branch` gibi) için `compile.ts` içindeki `chain`'e yeni bir `case` ve `Importer.statement` içinde bir case gerekir.

**Kumi'nin okuyabileceği yeni bir Luau sözdizimi eklemek.** `luau.ts`'yi düzenleyin: bir operatörse token'ı `symbols` içine ekleyin, ayrıştırmayı da `statement`, `simple` ya da `levels` içine ekleyin. Gerekirse `Expr` ya da `Stmt`'a yeni bir ağaç türü ekleyin, sonra bunu `import.ts` içindeki `Importer`'da (`value` ya da `statement`) ele alın, yoksa içe aktarıcı "Kumi has no node for this part of the line" hatasına düşer.

**Yeni bir event tipi eklemek.** Katalog girdisini `nodes.ts` içine ekleyin (`event.key/head/tail/outputs` ile `event` şekli). Sonra `import.ts` içinde parametre adlarını `eventShapes`'a, çağrı biçimini `eventOf`'a ekleyin. `compile.ts` içinde, On tick gibi zorunluysa "A loop needs On tick" kontrolünün yanına bir kontrol dışında hiçbir şey değişmez.

**Boşluğu ya da yerleşimi değiştirmek.** `layout.ts` başındaki sabitleri (`columnGap`, `rowGap`, `stackGap`, `under`) ya da `guessSize` içindeki boyutları düzenleyin; `layout.test.ts`'yi çalıştırın (çakışma yok, soldan sağa, idempotent). İçe aktarılan node'ların ilk yerleşimi için `import.ts` içindeki `gapX`/`gapY` kullanılır, ama `tidy`'nin zaten `importCode`'un sonunda çalıştığını unutmayın.
