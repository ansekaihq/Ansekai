# frontend-kumi: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Oyun geliştiricileri sunucu kodunu Luau ile yazar (Lua'nın küçük ve hızlı bir lehçesi). Bu kod sunucuda bir **plugin** (istemcinin çağırdığı bir RPC, bir hook, zamanlanmış bir iş), bir **loop** (oyunun her tick'inde çalışan kod) ya da bir **room** (tek bir maçın kodu: katılma, ayrılma, mesaj, tick) olarak çalışır. **Kumi**, bu kodu yazmanın görsel yoludur. Panelde (`Ansekai/frontend` içindeki web arayüzü) kutular (node) ve teller çizersin, panel çizimi Luau metnine çevirir. Sunucu çizimi hiç görmez. Yalnızca Luau'yu çalıştırır.

Bu modül, Kumi'nin frontend içindeki motorudur: `Ansekai/frontend/src/lib/kumi` klasörü. Düz TypeScript'tir. Ekranı, ağı ve veritabanı yoktur. Sadece veriyi veriye çevirir:

- bir **graf** (node'lar, teller, değişkenler) **Luau metnine** (`compile.ts`),
- **Luau metni** tekrar **grafa** (`import.ts`, okuyucusu `luau.ts`),
- dağınık bir graf **düzenli** bir grafa (`layout.ts`),
- ayrıca her node tipinin **kataloğu** burada durur (`nodes.ts`).

## Sistemde nerede durur

```
sunucu (main / node)  --graf JSON'unu saklar-->  panel editörleri
                                                    |
   plugin-editor.tsx, loop-editor.tsx,              | readGraph(value)
   template-editor.tsx  --------------------------->|  (graph.ts)
                                                    v
   kumi-area.tsx (tuval) --compile / tidy / nodeDef / nodeDefs--> lib/kumi
   script-area.tsx (Luau sekmesi) --importCode / compile / defaultValues--> lib/kumi
                                                    |
                                       Luau metni ve graf sunucuya geri gider
```

Çağıranlar (hepsi `Ansekai/frontend/src/app/dashboard/games/[gameId]` içinde): `kumi-area.tsx`, `script-area.tsx`, `plugins/[pluginId]/plugin-editor.tsx`, `loops/[loopId]/loop-editor.tsx`, `rooms/[templateId]/template-editor.tsx`. Modül kendi dışında hiçbir şeyi çağırmaz. Sunucu yalnızca Luau metnini alır. Sunucudaki Luau hata verirse panel hata metnini `nodeOfError`'a verir ve ışığı yanacak node'u bulur.

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `graph.ts` | Graf tipleri (`Graph`, `GraphNode`, `GraphEdge`, `Variable`, `PinType`, `KumiKind`, `Value`), `emptyGraph`, `readGraph` | [bölüm 1: graph.ts](part-1.md#ansekaifrontendsrclibkumigraphts--grafın-veri-şekilleri) |
| `compile.ts` | `compile` (graftan Luau'ya, satır haritası ve sorunlarla), `nodeOfError`, `fits`, `pinsOf` | [bölüm 1: compile.ts](part-1.md#ansekaifrontendsrclibkumicompilets--graftan-luauya) |
| `layout.ts` | `tidy` (düzenli satır ve sütunlar), `guessSize` | [bölüm 1: layout.ts](part-1.md#ansekaifrontendsrclibkumilayoutts--tidy-düğmesi) |
| `luau.ts` | `tokens` ve `parse`: Kumi'nin çizebildiği Luau parçası için okuyucu, `LuauError` | [bölüm 1: luau.ts](part-1.md#ansekaifrontendsrclibkumiluauts--bir-luau-okuyucusu) |
| `import.ts` | `importCode` (Luau'dan grafa), `Importer`, katalogdan kurulan şablonlar | [bölüm 1: import.ts](part-1.md#ansekaifrontendsrclibkumiimportts--luaudan-grafa) |
| `compile.test.ts` | Derleyici testleri | [bölüm 1](part-1.md#ansekaifrontendsrclibkumicompiletestts--derleyicinin-testleri) |
| `import.test.ts` | İçe aktarıcı testleri (gidiş-dönüş dahil) | [bölüm 1](part-1.md#ansekaifrontendsrclibkumiimporttestts--içe-aktarıcının-testleri) |
| `layout.test.ts` | `tidy` testleri | [bölüm 1](part-1.md#ansekaifrontendsrclibkumilayouttestts--tidy-testleri) |
| `nodes.ts` | Node kataloğu: `nodeDefs`, `nodeDef`, `defaultValues`, `hooks`, `luauString`, `argumentList`, `mailParams`, `NodeDef`, `Pin`, `Field`, `Category` tipleri | [bölüm 2: nodes.ts](part-2.md#ansekaifrontendsrclibkuminodests--tüm-kumi-düğümlerinin-kataloğu) |

Sınırlar ve sabitler: [bölüm 1](part-1.md#ayarlar-sabitler-ve-sınırlar), [bölüm 2](part-2.md#ayarlar-sabitler-ve-sınırlar). Tuzaklar: [bölüm 1](part-1.md#dikkat-edilmesi-gerekenler), [bölüm 2](part-2.md#dikkat-edilmesi-gerekenler). Tarifler: [bölüm 1](part-1.md#nasıl-değiştirilir), [bölüm 2](part-2.md#nasıl-değiştirilir). Mimari bakış: [ARCHITECTURE.tr.md](../../../frontend/src/lib/kumi/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Node**: bir kutu. Katalogdan bir `type`'ı, bir yeri (`x`, `y`) ve `values`'u (ayarları) vardır.
- **Pin**: bağlantı noktası. Girişler solda, çıkışlar sağda.
- **Beyaz tel (exec)**: neyin neyden sonra çalışacağını söyler. **Renkli tel**: bir değer taşır.
- **Şekiller (shape)**: `event` (giriş noktası, bir Luau fonksiyonu açar), `statement` (bir şey yapar, `call`'ı vardır), `pure` (bir değer, satırın içine yazılır, `expression`'ı vardır), `flow` (Branch, For each... bunları derleyici elle yazar).
- **Kind**: `plugin`, `loop` ya da `room`. Her node tipi hangi kind'larda kullanılabileceğini söyler.
- **Problem (sorun)**: graf düzgün derlenemezse bir node üzerinde gösterilen `{ node, message }`.
- **Satır haritası**: `compiled.lines[i]`, `i+1`. satırı yazan node'dur. Sunucudan gelen hata node'unu böyle bulur.
- **Şablon (template)**: içe aktarıcı her katalog node'unu işaret girdileriyle bir kez çalıştırır, yazdığı Luau'yu ayrıştırır, sonra gerçek kodu bu şablonlara karşı eşleştirir. Bu yüzden içe aktarıcı ve derleyici gidiş-dönüş uyumlu kalır. Send mail'in şablonu her çağrı için ayrı kurulur, çünkü girişleri e-postanın parametreleridir.
- **Variable (değişken)**: graf seviyesinde bir değer. Üretilen dosyanın başında bir `local` olur; böylece loop ve room'lar tick'ler arasında değeri korur.

## Yeni gelen için okuma sırası

1. Bu dosya, sonra [bölüm 1](part-1.md) başından "Dosyalar"a kadar (iki akış şeması).
2. [bölüm 2](part-2.md) "Bu bölüm nedir" ve "Baştan sona nasıl çalışır": dört şekil.
3. `graph.ts` girdileri, sonra `compile.ts` (`compile` ve iç yardımcıları).
4. `nodes.ts` yardımcıları (`event`, `statement`, `pure`, `api`) ve bir liste, örneğin `services`.
5. `luau.ts`, sonra `import.ts`, sonra `layout.ts`.
6. Testler, `compile.test.ts` ile başla; sonra bütün resim için [ARCHITECTURE.tr.md](../../../frontend/src/lib/kumi/ARCHITECTURE.tr.md).
