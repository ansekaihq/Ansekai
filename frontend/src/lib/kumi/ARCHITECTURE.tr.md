# Kumi frontend motoru: mimari

Kumi, Ansekai sunucu kodunu yazmanın görsel yoludur. Panel (web arayüzü) geliştiricinin node ve tel çizmesini sağlar. Bu klasör çizimi Luau'ya (sunucunun plugin, loop ya da room olarak çalıştırdığı dil) ve geri çevirir. Her fonksiyonun ayrıntılı girdisi rehberdedir: `Ansekai/guide/tr/frontend-kumi/` (`README.md`, `part-1.md`, `part-2.md`).

## Parçalar ve birbirleriyle konuşması

```
            graph.ts   (tipler, emptyGraph, readGraph)
               ^
               | yalnızca tipler
 nodes.ts  <---+-------------------------------+
 (katalog)     |                               |
   ^   ^       |                               |
   |   |   compile.ts  --- fits, pinsOf        |
   |   |   (graf -> Luau)                      |
   |   +-- import.ts  --- luau.ts (parse) kullanır
   |       (Luau -> graf)        |             |
   |            |                v             |
   +------ layout.ts (tidy) <----+ (importCode tidy ile biter)
```

- `nodes.ts` katalogdur. Her node tipinin Luau'da ne yazdığını bilen tek yer burasıdır. Diğerleri onu `nodeDef`, `nodeDefs`, `defaultValues` ile okur.
- `graph.ts` yalnızca şekilleri ve güvenli bir okuyucuyu tutar.
- `compile.ts` bir grafı ve kataloğu okuyup Luau yazar.
- `luau.ts`, Kumi'nin çizebildiği Luau alt kümesi için tokenizer ve parser'dır.
- `import.ts`, `luau.ts` ve kataloğu kullanıp graf kurar, sonra `layout.ts`'ten `tidy` çağırır.
- `layout.ts` yalnızca node'ları taşır.

Klasörün dışındaki çağıranlar (`Ansekai/frontend/src/app/dashboard/games/[gameId]` içinde): `kumi-area.tsx` (tuval: `compile`, `nodeOfError`, `fits`, `pinsOf`, `tidy`, katalog), `script-area.tsx` (Luau sekmesi: `importCode`, `compile`, `defaultValues`, `nodeDef`, `emptyGraph`), ve `plugin-editor.tsx`, `loop-editor.tsx`, `template-editor.tsx` (`readGraph`). Klasör kendi dışında hiçbir şey çağırmaz.

## Ana veri akışları

Kaydetme (graftan Luau'ya):

```
editörde değişiklik -> compile(graph, kind)
   1 teller kontrol edilir (fits, exec çıkışı başına bir beyaz tel)
   2 node'lar kontrol edilir (bilinen tip, bu kind'da izinli mi)
   3 değişkenler ve local'ler adlandırılır (result3 = pin + node sırası)
   4 her event için, yukarıdan aşağı: baş, local'ler, chain(...), kuyruk
   5 artıklar: ulaşılmayan node'lar, "needs On tick", "no event"
   -> { source, lines, problems }
sunucu source'u çalıştırır -> hata metni ":12:" -> nodeOfError(compiled, error) -> node id
```

Luau'yu graf olarak açma:

```
script-area -> importCode(source, kind)
   parse(source) -> Stmt[]            (hatada satırlı LuauError)
   Importer.run: local = değişken, çağrı = event
     drawEvent -> block -> statement -> value -> fromTemplate -> feed
   tidy(graph)
   -> { graph } ya da { error, line }
```

Kayıtlı grafı açma: üç editör, sunucunun verdiği şeye `readGraph(value)` uygular. Bozuk parçalar atılır, hata vermez.

## Durum ve nerede durduğu

- Graf: düz JSON'dur. Editörlere aittir, sunucu onu plugin, loop ya da room şablonuyla birlikte saklar. Bu klasör kendisi hiçbir şey saklamaz (burada veritabanı ve dosya yok).
- Bellek: tek bir modül değişkeni, `import.ts` içindeki `templates`. `templatesOf()` onu katalogdan tembelce kurar ve yeniden kullanır. Send mail bunun içinde değildir: girişleri e-postasının parametreleridir, bu yüzden `mailTemplateOf` her çağrı için ayrı bir tane kurar. Bu klasörde onu sıfırlayan bir şey yoktur.
- `compile`, `tidy` ve `readGraph` saftır: aynı girdi, aynı çıktı; girdiyi değiştirmezler.

## Thread'ler ve kilitler

Tarayıcıda (ve testlerde `node --test` ile) çalışan düz TypeScript. Thread yok, kilit yok, async yok. Her fonksiyon eşzamanlıdır.

## Nasıl bozulur ve nasıl toparlanır

- `readGraph`, obje olmayan girdi için `null` döner ve bozuk node, edge ve değişkenleri atar.
- `compile` bozuk graf için asla hata fırlatmaz. Node'lar üzerinde `problems` kaydeder ve yine de source döner. Beyaz tel ve pure node döngüleri bir problemle reddedilir. 60'tan derin iç içe geçme reddedilir.
- `importCode`, bir `LuauError`'u `{ error, line }` yapar. Diğer hatalar yeniden fırlatılır.
- Desteklenmeyen Luau (`while`, `repeat`, `goto`, `break`, `continue`, kendi fonksiyonların, tipler, backtick, `...`, `[k] = v` anahtarları) sessizce atlanmaz, satır numaralı hata olur.
- Editör, mesajı node üzerinde ya da satırda göstererek toparlanır.

## Güvenlik sınırları

- Sunucu çizime asla güvenmez: yalnızca Luau metnini, kendi Luau sandbox'ında (plugin'lerin çalıştığı kısıtlı yer) çalıştırır.
- `readGraph`, sunucudan gelen veride id, ad, `x` ve `y` tiplerini kontrol eder.
- Metin sabitleri `luauString`'den (kaçış) geçer. Adlar `identifier`'dan ve `keywords` listesinden geçer; böylece bir değişken Luau kelimesini ya da üretilen kodun kullandığı bir adı alamaz. `rpc` ve `job` event adları `^[A-Za-z_][\w.-]*$` ile eşleşmelidir.
- Send mail node'u bir şablonun adını tutar, e-postanın metnini asla. Parametrelerinin adları koda girmeden önce `^[a-z][a-z0-9_]{0,39}$` ile eşleşmek zorundadır (`mailParams`) ve kişinin seçtiği her şey `luauString` ile yazılır.
- Katalog yalnızca sandbox'ta gerçekten var olanı sunar. Olmayan bir fonksiyon için node derlenir ama sunucuda hata verir.
- Kind kontrolleri (plugin, loop, room) kullanıcı rahatı için burada yapılır; gerçek zorlama sunucudadır (unclear: bu modülde okunmadı).

## Performans sınırları

- `chain` içinde iç içe geçme derinliği: 60. Birden çok beyaz telin girdiği bir node her yol için bir kez yazılır, yani kod yol sayısıyla büyüyebilir.
- Luau bir fonksiyonda yaklaşık 200 local'e izin verdiği için local'ler `local` satırı başına 20 tane tanımlanır.
- `tidy` boyutları, editör ölçülmüş boyut vermedikçe `guessSize`'dan gelir. Bu klasörde başka sınır konmamıştır.

## Nasıl test edilir

`node --test src/lib/kumi/*.test.ts` çalıştır (`npm test` onu panelin diğer testleriyle birlikte çalıştırır).

- `compile.test.ts`: üretilen metin, satır haritası, problemler ve katalogdaki her node'u desteklediği her kind'da derleyen bir test.
- `import.test.ts`: elle yazılmış Luau'dan grafa, hata satırları, gidiş-dönüşler (derle, içe aktar, derle: aynı şekil) ve şablonunu, dilini ve parametrelerini koruyan bir e-posta.
- `layout.test.ts`: çakışma yok, teller soldan sağa, tidy idempotent.
- `LUAU_COMPILE` ortam değişkenini `luau-compile` programına ayarlarsan, derleyici ve içe aktarıcı çıktıları gerçek Luau derleyicisiyle de kontrol edilir.

## Nasıl eklenir ya da değiştirilir

- **Yeni API çağrısı node'u**: `nodes.ts` içinde uygun listeye bir `api(...)` satırı ekle. Derleyici ve içe aktarıcı kendiliğinden alır. Testleri çalıştır ve bir CHANGELOG satırı ekle.
- **Pinleri dışarıdan gelen node, Send mail gibi**: pinlere karar veren şeyi `hidden` bir alanda tut, `inputs(values)` onu okusun ve içe aktarıcıya `mailTemplateOf` gibi kendi yolunu ver.
- **Yeni problem türü**: `compile` içinde `problem(nodeId, "text")` çağır; `node`, `wire`, `graph` yardımcılarıyla test ekle.
- **Yeni event**: şekli `event` ve benzersiz `key`'li katalog girdisi; parametrelerini `import.ts` içindeki `eventShapes`'e, çağrı biçimini `eventOf`'a ekle.
- **Kendi akış kontrolü olan node**: `compile.ts` içinde `chain`'e ve `import.ts` içinde `Importer.statement`'a yeni bir `case`.
- **Yeni Luau sözdizimi**: `luau.ts` içinde `symbols`, `statement`, `simple` ya da `levels`; sonra `Importer`'da ele al.
- **Yeni hook**: adı `nodes.ts` içindeki `hooks`'a ekle; sunucunun ve `completions.ts`'in kendi listeleri vardır.
- **Yerleşim aralığı**: `layout.ts` başındaki sabitler, sonra `layout.test.ts` çalıştır.
- Bir node `type`'ını asla yeniden adlandırma: kayıtlı graflar ve içe aktarıcı onu kullanır. `lines`'a asla doğrudan push etme: `emit` kullan.
