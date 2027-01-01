# frontend-lib — bölüm 2: açılış sayfası metinleri, yasal metinler ve küçük yardımcılar (landing.ts'den world-file.ts'ye)

## Bu bölüm nedir

Ansekai, çok oyunculu oyunlar için bir backend'dir. Web sitesi `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. `frontend/src/lib` klasörü, sayfaların ve bileşenlerin içe aktardığı (import) düz TypeScript yardımcılarını barındırır. Bu bölüm, klasörün ikinci yarısını alfabetik sırayla kapsar: `landing.ts`, `legal.ts`, `listing.ts`, `markdown.ts`, `metrics.ts`, `modules.ts`, `pages/` klasörü, `paddle.ts`, `ping.ts`, `plan-cards.ts`, `plans.ts`, `return-to.ts`, `site-data.ts`, `site-fetch.ts`, `site.ts`, `sitemaps.ts`, `starter-code.ts`, `use-regions.ts` ve `world-file.ts`.

Bilinmesi gereken kelimeler. **main**, site ile yönetim panelini barındıran sunucudur. **node**, ağdaki, yalnızca oyun çalıştıran, sitesi olmayan başka bir Ansekai sunucusudur. **room** (oda), sunucuda çalışan kısa ömürlü bir oyun oturumudur. **plugin**, **loop** ve **room template** (oda şablonu), bir oyun sahibinin yazdığı Luau betikleridir (Luau, sunucunun çalıştırdığı betik dilidir). **Kumi**, bu betikleri düğümler (node) olarak çizmenin görsel yoludur. **Tsunagi** io_uring tabanlı ağ motorudur, **Kura** dosya/nesne deposudur. **World** (dünya), odaların kullandığı kayıtlı bir fizik sahnesidir (duvarlar, zeminler, kutular). **Paddle**, planları satan ödeme şirketidir. **Panel**, sitenin giriş yapılmış kontrol panelidir; **yönetici tarafı** (admin side), site sahibinin siteyi düzenlediği gizli bir sayfadır.

Bu dosyaların çoğu ya veri (açılış sayfasının metni, yasal sayfaların metni, modül ayarları için seçenek listeleri) ya da küçük yardımcılar (bir sayıyı biçimlendirmek, ping ölçmek, Paddle yüklemek, bir dünya dosyasını okumak) barındırır. İki dosya backend ile konuşur: `site-fetch.ts` ve `listing.ts`. Buradaki dosyaların hiçbiri diskte bir şey değiştirmez. Yalnızca `paddle.ts`, `use-regions.ts`, `ping.ts` ve `return-to.ts` tarayıcıya dokunur (script etiketi, ağ, sessionStorage).

## Baştan sona nasıl çalışır

En önemli akış "bir ziyaretçi ana sayfayı açar" akışıdır.

```
browser -> custom server.mjs (adds header x-ansekai-client = visitor address)
        -> Next page app/page.tsx
              getSite()  [site.ts]  -> fetchSite(client) [site-fetch.ts] -> GET backend /api/site
              publicOffers(client) [listing.ts]         -> GET backend /api/billing/offers
              landingContent(language, site.content) [landing.ts]
                    = merge(default text of that language, text the admin changed)
              plansOnShow(site, offers) [listing.ts]    -> the plans a visitor can have
              cardsOf(pricing, plans, language) [plan-cards.ts] -> the pricing cards, with perksOf [plans.ts]
              monthlyPrice(plan, offers) [listing.ts]   -> price for search engines and llms.txt
              heroScenes(site.hero, language) [hero.ts] -> the scenes behind the headline
              page uses crew / panelGames / panelChart / codeSamples [site-data.ts]
```

1. Ziyaretçinin adresi, özel sunucu tarafından bir başlığa (header) konur. `getSite` bunu okur ve `fetchSite`'a verir. Backend bunu "bu makine" ile "internet"i ayırt etmek için kullanır (herkese açık olmayan bir site yalnızca üzerinde çalıştığı makineye cevap verir).
2. Backend kapalıysa veya hata dönerse, `fetchSite` kapalı bir site olan `fallbackSite`'ı döndürür. Özel bir site, sunucusu çöktü diye asla açılmamalıdır.
3. Açılış metni büyük bir nesnedir. Kodda varsayılan bir İngilizce ve varsayılan bir Türkçe kopya vardır. Yönetici kelimeleri değiştirebilir ve yalnızca değişiklikler kaydedilir (`changedFrom`). Sayfa çizilirken `landingContent`, kaydedilmiş değişiklikleri varsayılanın üstüne koyar (`merge`). Koda sonradan eklenen bir alan, eski sitelerde de varsayılanını göstermeye devam eder.
4. Arama motoru dosyaları (`robots`, `sitemap.xml`, `llms.txt`) sitenin gösterilip gösterilemeyeceğine karar vermek için `listed(site)` kullanır, XML yazmak için de `sitemaps.ts` kullanır.

İkinci akış, "bir oyun sahibi plugin düzenler": panel sayfaları `plugin-list.tsx`, `loop-list.tsx` ve `room-list.tsx`, yeni bir betiğin editörünü doldurmak için `pluginStarter`, `loopStarter`, `roomStarter` işlevlerini çağırır. Modüllerin ayar sayfaları `modules.ts` içindeki seçenek listelerini okur.

Üçüncü akış, "ödeme": `checkout-form.tsx` ve `balance-view.tsx`, `loadPaddle` işlevini çağırır (sayfa başına bir kez), sonra toplamları duymak için `onPaddleEvent`, ardından `Checkout.open` çağrılır.

## Dosyalar

### `frontend/src/lib/landing.ts` — açılış sayfasının her kelimesi, İngilizce ve Türkçe, ve birleştirme mantığı

Bu en büyük dosyadır. `LandingContent` tipini (açılış sayfasının her bölümü için bir alan), iki tam varsayılan kopyayı (`english`, `turkish`), bölümlerin sırasını ve varsayılanları yöneticinin değiştirdikleriyle birleştiren üç işlevi tanımlar. Resimler, grafik verisi ve kadranların dolgusu kodda kalır (`site-data.ts`); burada yalnızca kelimeler ve listeler bulunur. Her bölümde, yöneticinin gizleyebilmesi için bir `visible` bayrağı vardır. Dosyanın başındaki yorum şunu söyler: yönetici her şeyi değiştirebilir ve her bölümü gizleyebilir.

#### `type Item<Fields extends string>`
Özel bir yardımcı tip: anahtarları verilen isimler, değerleri ise hep string olan bir nesne. `Item<"title" | "text">` ifadesi `{ title: string; text: string }` demektir. Yalnızca büyük tipi kısa tutmak için vardır.

#### `type LandingContent`
Tüm açılış metninin şekli. Bölümler, tipteki sırayla:
- `seo`: `visible` (false ise arama motorları siteyi listeleyemez), arama sonuçları ve paylaşılan bağlantılar için `title`, `description`.
- `nav`: üst menünün kelimeleri: games, features, rooms, panel, engine, developers, docs, pricing, faq, start, open.
- `hero`: en üstteki büyük başlık ve metin.
- `stats`: dört canlı sayının kelimeleri (online, matches, games, uptime). Sayılar sunucudan gelir; burada yalnızca etiketler vardır. İki dilde de varsayılan `visible: false`, çünkü yeni bir sunucu boş görünürdü. Yönetici açar.
- `highlights`: bir motor sırasının üstündeki "Works with" etiketi. Motorların kendisi `engines` içinden gelir.
- `quickstart`: başlık ve üç `steps`, her biri `title`, `text`, `code` içerir.
- `marquee`: bir etiket ve `{ name, genre }` öğelerinden oluşan `games` listesi. Varsayılan boş listedir; yönetici bu sunucunun gerçek oyunlarını seçer.
- `world`: üç adım (oyuncular gelir, maç kurulur, dünya canlıya geçer).
- `worlds`: Worlds özelliğinin kartı: başlık, metin, üç adım, iki katmanının adları (`sees`, `checks`) ve bir hareket için söylenen (`wall`, `back`).
- `games`: başlık ve dört `cards` (Action, Adventure, RPG, Survival).
- `features`: başlık, `matchmaking`, `regions` (canlı bölge ping kutusunun kullandığı birçok etiket: closest, server, servers, measuring, connection, jitter, webtransport, ready, missing), `saves`, `liveOps` (bir `tiers` listesiyle), `economy`.
- `rooms`: başlık, metin, `rewind` (gecikme telafisi; `saw` ve `now` bir resmin etiketleridir), `ticks`, `delta` (yalnızca değişenler; `json` ve `binary` etiketlerdir).
- `physics`: başlık, metin, `three` (Jolt 3D), `two` (Box2D 2D), `facts` listesi, `live` alt yazısı.
- `kumi`: başlık, metin, `points` listesi ve `mistake` (bir düğümün üzerine çizilen örnek hata mesajı).
- `connections`: başlık, metin, `{ name, text, browsers, lost }` öğelerinden oluşan `modes` listesi, ayrıca `browsers`, `lost`, `waits`, `drops`, `security` etiketleri ve `ciphers` (şifre adlarının listesi).
- `panel`: başlık, metin ve sahte panel resminin üç etiketi.
- `network`: başlık, metin, grafik alt yazıları ve 90 günlük durum çubuğu için birçok durum kelimesi (operational, degraded, underMaintenance, noData, quiet, regionDown, stopped, minutes, hours...). `regionDown` bir `{region}` yer tutucusu kullanır; `minutes` ve `hours` `{n}` kullanır.
- `engine`: Tsunagi bölümü; üç `gauges` (`value`, `label`) ve bir `footnote`.
- `files`: Kura bölümü, bir "Load game" resmi, üç `slots`, bir dipnot.
- `testing`: sanitizer'lar ve fuzzer'lar, iki `numbers`, bir dipnot.
- `developers`: başlık, metin ve docs düğmesinin etiketi.
- `engines`: `name`, `status`, `state`, `text`, `install`, `link`, `href` içeren SDK kartlarının listesi. Bir yorum, status değerinin `ready`, `progress` veya `soon` olduğunu ve etiketin rengini seçtiğini söyler; boş bir `href` bağlantı göstermez.
- `demos`: Ansekai ile yapılmış oyunlar (`name`, `tags`, `text`, `uses`, `download`, `href`, `store`).
- `jams`: başlık, metin ve game jam şeritlerinin kelimeleri (`{date}` ile `until`, `game`, `{count}` ile `rooms`, `roomTicks`, `loops` ve `loopTicks`, `more`). Jam'lerin kendisi admin'in Game Jams sayfasından gelir, bölüm yalnızca biri açılış sayfası için seçiliyken görünür. Bkz. [ana sayfadaki şeritler](../frontend-jams/part-1.md#ana-sayfadaki-şeritler).
- `stories`: müşteri alıntıları (`quote`, `name`, `role`, `studio`).
- `pricing`: başlık, etiketler (`popular`, `monthly`, `yearly`, `perMonth`, `perYear`), `{time}`, `{price}`, `{every}` içeren `trial` şablonu, birim kelimeleri (`day`, `days`, `week`, `weeks`, `month`, `months`) `free` ve `choose` düğmeleri (`{plan}` ile) ve `plans`: `PlanWords`, yalnızca adminin bir planın sözleri yerine yazdıkları (`name`, `note`, `action`, `perks`), planın adıyla bulunur. Kartların kendisi sunucunun planlarından gelir, bkz. `plan-cards.ts`; fiyatlar ve denemeler ödemeler açıkken Paddle'dan gelir.
- `faq`: başlık ve `{ question, answer }` öğelerinden oluşan `items`.
- `closing`: başlık ve düğme.
- `footer`: `note` ve `credit` (sanat katkı bilgileri).

#### `type SectionId`
`keyof LandingContent`: yukarıdaki bölüm adlarından biri. `sectionOrder` için ve yönetici editörü tarafından kullanılır.

#### `type StoredContent`
`Partial<Record<Language, Partial<LandingContent>>>`: yöneticinin sakladığı şey. Her dil için yalnızca değiştirilmiş kısımlar. `Language`, `@/lib/i18n` içinden gelen `"en"` veya `"tr"` değeridir.

#### `const english` (özel)
Varsayılan İngilizce `LandingContent`'in tamamı. Bilmeye değer gerçekler, hepsi dosyadaki değerlerden alınmıştır:
- `stats.visible` `false`, `stories.visible` `false`, `marquee.games` `[]`, `demos` tek öğe içerir: Inkpop (Android, Godot, 2 ila 8 oyuncu, `ansekai.dev` üzerinde bir APK indirme bağlantısıyla).
- `engines.items` Web (npm `@ansekai/web`), Godot (AssetLib), Unity (git URL'sinden Package Manager) öğelerini listeler, hepsi `status: "ready"`; ve Unreal, `status: "soon"` ile, install ve link boş.
- Fiyat planları: boş bir liste. Bu dosyada hiçbir plan, fiyat ya da limit durmaz, onları sunucunun dediğinden `plans.ts` içindeki `perksOf` yazar.
- Pazarlama sayıları (motor kadranları saniyede 1,84M HTTP isteği, saniyede 4M UDP paketi, 4,6 µs; dosyalar saniyede 23K yazma, 390 MB/s, 18.524 cevaplanan yazma; testler 150M+ ve 124K) bu dosyada yalnızca metindir. Buradaki hiçbir şey bunları ölçmez. Nereden geldikleri (belirsiz: kodda dipnot metni dışında bir kaynak yok).
- Fizik metni Jolt Physics 5.3 ve Box2D 3.1'i, bir dünyada 4096 gövdeye (body) kadar desteği söyler. Bunlar yalnızca metindir.

#### `const turkish` (özel)
Aynı yapı Türkçe olarak. Aynı bayraklar (stats ve stories gizli), aynı demo. Bazı Türkçe sayı biçimleri bilerek farklıdır (`1,84M`, `4,6 µs`, `18.524`). `kumi.mistake` değerinin İngilizceye benzer biçimde kalması ("Value bir değer bekliyor") kodda yazıldığı gibidir.

#### `export const defaultContent: Record<Language, LandingContent>`
`{ en: english, tr: turkish }`. Burada `landingContent` tarafından ve `admin-panel.tsx` tarafından kullanılır (yönetici editörü varsayılanları gösterir ve neyin değiştiğini hesaplar).

#### `export const sectionOrder: SectionId[]`
Bölümlerin sayfada ve yönetici editöründe görünme sırası: seo, nav, hero, stats, highlights, quickstart, jams, marquee, world, worlds, games, features, rooms, physics, kumi, connections, panel, network, engine, files, testing, developers, engines, demos, stories, pricing, faq, closing, footer. `LandingContent`'in her anahtarı bu listede olmalıdır, yoksa yönetici onu sırayla düzenleyemez (belirsiz: kod bunu otomatik olarak denetlemez).

#### `function isObject(value)` (özel)
Tip koruyucu (type guard): null olmayan ve dizi olmayan bir nesne için true. `merge`, `changedFrom` ve `landingContent` tarafından kullanılır.

#### `function merge<Value>(base, stored)` (özel)
Kaydedilmiş metni bir varsayılanın üstüne koyar. Kurallar:
- İkisi de düz nesne ise: base'i kopyala, sonra base'in her anahtarı için `stored[key]` ile özyinelemeye (recurse) gir. Yalnızca stored nesnesinde bulunan anahtarlar atılır (yalnızca base anahtarları gezilir). Bu, koddan kaldırılan bir alanın eski kayıtlı veriden kaybolması, koda eklenen bir alanın ise varsayılanını göstermesi demektir.
- Base bir dizi ise: stored değer bir diziyse onu kullan, değilse base'i. Diziler bütün olarak değiştirilir, öğe öğe birleştirilmez.
- Aksi halde: stored değeri yalnızca `typeof` değeri base'in `typeof` değerine eşitse kullan, değilse base'i. Yani bir sayı bir string'in yerine geçemez. `undefined` bu testi geçemez ve base'e düşer.
Örnek: base `{ hero: { title: "A", text: "B" } }`, stored `{ hero: { title: "X" } }` sonucu `{ hero: { title: "X", text: "B" } }` verir.
Sınır durumu: bir string alanı için saklanmış `null` yok sayılır (typeof object, string'e karşı).

#### `export function changedFrom(base, value)`
`merge`'ün tersi. Yalnızca varsayılandan farklı olanı döndürür, hiçbir şey farklı değilse `undefined` döndürür.
- İkisi de nesne: `value`'nun anahtarlarını gez, özyinelemeye gir, `undefined` olmayan sonuçları tut, küçük nesneyi döndür, boşsa `undefined` döndür.
- Aksi halde: `JSON.stringify` ile karşılaştır; eşitse `undefined`, farklıysa `value` döner.
Neden: sonradan iyileştirilen bir varsayılan metnin, ona hiç dokunmamış sitelere de ulaşması için. Diziler bütün olarak karşılaştırılır (tek bir öğe değişse bütün dizi saklanır). Kaydederken `app/[admin]/admin-panel.tsx` tarafından çağrılır.
Sınır durumu: `JSON.stringify` anahtar sırasını karşılaştırır; aynı veriye sahip ama anahtar sırası farklı iki nesne değişmiş sayılır (yalnızca nesne olmayan karşılaştırmada önemlidir, çünkü nesneler özyinelemeyle gezilir).

#### `export function landingContent(language, stored)`
Sayfaların çağırdığı tek işlev. `stored`, `site.content`'tir (tipi unknown, backend'den gelir). Düz bir nesneyse `stored[language]` alınır ve `defaultContent[language]` üzerine birleştirilir; değilse düz varsayılan döndürülür. Çağıranlar: `app/page.tsx`, `app/robots.ts`, `app/llms.txt/route.ts`, `app/share-image/route.tsx`, `app/[admin]/admin-panel.tsx` ve `listing.ts` (`listed`). Yan etkisi yoktur.

### `frontend/src/lib/legal.ts` — kullanım şartları, gizlilik politikası ve iade politikası, İngilizce ve Türkçe

Üç yasal sayfanın metnini ve kimin sattığını dolduran bir işlevi barındırır. Satıcının bilgilerini yönetici girer; metinde `{name}`, `{address}`, `{email}`, `{country}` ve `{site}` (alan adı) yer tutucuları vardır. Backend, bir kullanıcının hangi sürümü kabul ettiğini saklar ve aynı sürüm string'ine sahiptir.

#### `export const legalVersion`
`"2026-12-29"`: yasal metindeki son değişikliğin günü. Yorum, backend'in bunu her kabulle birlikte sakladığını ve aynısına sahip olduğunu söyler. Yasal metni değiştirirseniz bu tarihi değiştirin ve backend'deki kopyayı da değiştirin (belirsiz: backend'in bunu tam olarak nerede tuttuğu; bu dosya yalnızca "aynısına sahip" der). `components/legal/legal-page.tsx` tarafından kullanılır.

#### `export type LegalDocument`
`"terms" | "privacy" | "refunds"`.

#### `export type Legal`
`{ name?, address?, email?, country? }`: satıcı bilgileri, hepsi isteğe bağlı. `Site.legal` içinden gelir.

#### `type Section`, `type Text` (özel)
`Section`, `{ heading, paragraphs[] }`'dir. `Text`, `{ title, lead, sections[] }`'dir.

#### `export const legalPaths`
Belgeden URL yoluna eşleme: `/terms`, `/privacy`, `/refunds`. Ana sayfa, yönetici yasal editörü, site haritası parça rotası (`app/sitemaps/[name]/route.ts`), `llms.txt` ve `components/legal/legal-links.tsx` ile `legal-page.tsx` tarafından kullanılır.

#### `const english` ve `const turkish` (özel)
Her dil için `Record<LegalDocument, Text>`. Kısaca ne söylediklerini (metinden okunmuştur, hukuki görüş değildir):
- Kullanım şartları: on bölüm (biz kimiz, hizmet, hesabınız, planlar ve ödeme, iadeler, kabul edilebilir kullanım, oyunlarınız ve oyuncu verisi, sorumluluk, sona erdirme, değişiklikler ve hukuk). Şunları anar: odalar bellekte yaşar ve en fazla 24 saat; Paddle.com Merchant of Record'dur; bir planın ayda içerdiği kullanım planın yanında gösterilir, burada hiçbir plan ya da tutar anılmaz; aşım yalnızca kullanıcının koyduğu limitlere kadardır, bir doların üzerine çıkınca haftalık tahsil edilir; bizim bir adresimizden giden mailler de kullanımdır ve yalnızca onları bekleyen oyunculara gidebilir; plan değiştirmek iptal edip yenisini satın almak demektir.
- Gizlilik: İngilizce'de dokuz bölüm. Türkçe'de on bölüm vardır ("toplama yöntemi" eklenir) ve başlığı ayrıca KVKK'yı (Türk veri kanunu) ve GDPR'ı anar. Hesap verisi, kapatıldıktan sonra 30 güne kadar saklanır; reklam veya takip çerezi yoktur. Veriyi alanlar arasında, oyunların bizim bir adresimizden gönderdiği mailler için Amazon Web Services de vardır.
- İadeler: dört bölüm, ilk ödemede 14 gün içinde tam iade, yenilemeler ve aşım, yasanın gerektirdiği durumlar dışında iade edilmez.
İki dil ayrı metinler olduğundan, birindeki bir değişiklik diğerine elle kopyalanmalıdır.

#### `const texts`
İki dili birleştiren `Record<Language, Record<LegalDocument, Text>>`.

#### `const missing`
Bir satıcı bilgisi boş olduğunda görünen yedek metin: `"[set on the admin side]"` (en) ve `"[admin panelinden doldurulacak]"` (tr).

#### `export function legalText(language, document, legal, site)`
Yer tutucuları doldurulmuş bir `Text` döndürür. name, address, email, country alanlarının her biri için kırpılmış (trim) değeri veya `missing` metnini kullanır; böylece doldurulmamış bir sayfa açıkça görünür ve fark edilmeden canlıya çıkmaz. `site` alan adıdır. Özel `fill` işlevi `{name|address|email|country|site}` ifadelerini bir regex ile değiştirir. Yalnızca `lead` ve paragraflar doldurulur; `title` ve başlıklar olduğu gibi kopyalanır. Saf (pure) işlev. Çağıranlar: `components/legal/legal-page.tsx`, `app/[admin]/admin-legal.tsx` (önizleme) ve `lib/i18n.ts`.
Sınır durumu: başka adlı bir yer tutucu yazıldığı gibi kalır.

### `frontend/src/lib/listing.ts` — Paddle'ın ne sattığı ve arama motorlarının siteyi listeleyip listeleyemeyeceği

Küçük bir dosya, iki küçük iş, backend'i kullanır.

#### `export type PublicOffers`
Ya `{ enabled: false }` (ödemeler kapalı) ya da `{ enabled: true; intervals; offers }`. `intervals`, plan başına hangi faturalama aralıklarının var olduğunu söyler; `offers` fiyat tablosudur veya `null`'dır. `Intervals` ve `Offers` tipleri `@/lib/billing` içinden gelir.

#### `export async function publicOffers(client)`
`backendHeaders(client)` ve `cache: "no-store"` ile `{backendUrl}/api/billing/offers` adresine GET yapar. Başarılıysa JSON'u, OK olmayan bir cevapta veya herhangi bir hatada `null` döndürür (asla fırlatmaz). Ziyaretçi de birlikte gönderilir, çünkü herkese açık olmayan bir site yalnızca bu makineye cevap verir. Çağıranlar: `app/page.tsx` ve `app/llms.txt/route.ts`.

#### `export function listed(site)`
Yalnızca `site.public && site.landing && landingContent(site.language, site.content).seo.visible` olduğunda true. Sade bir dille: arama motorları ve yapay zekâ modelleri siteyi ancak herkese açıksa, açılış sayfası varsa ve yönetici listelenmeye izin verdiyse görür. Çağıranlar: `app/page.tsx`, `app/robots.ts`, `app/llms.txt/route.ts`, `app/sitemap.xml/route.ts`, `app/sitemaps/[name]/route.ts`.

#### `export function monthlyPrice(plan, offers)`
Bir plan için dolar cinsinden aylık `{ amount, currency }` döndürür. Ödemeler açıksa ve o plan için aylık bir teklif varsa, teklifin para birimiyle `cents / 100` olur. Aksi halde planın kendi fiyatı, para birimi `"USD"`.

#### `export function plansOnShow(site, offers)`
Bir ziyaretçinin alabileceği planlar, en ucuzu önce: `site.plans`; ödemeler açıkken Paddle kodu olmayan ücretli bir plan yoktur, hiçbir yere götürmezdi. Açılış sayfası, arama motorları için veriler ve `llms.txt` hep bunları gösterir.

### `frontend/src/lib/markdown.ts` — docs Markdown'ını güvenli HTML'e çevirir

Docs sayfaları yönetici Docs sekmesinde Markdown ile yazılır. Bu dosya, güvenli renderer'larla (renderer, çıktı üretici) tek bir `Marked` örneği oluşturur (`marked` kütüphanesinden, GitHub tarzı Markdown açık). Ham HTML metin olarak gösterilir; bağlantılar ve resimler yalnızca güvenli yerlere gidebilir.

#### `function escape(text)` (özel)
`& < > " '` karakterlerini HTML varlıklarıyla (entity) değiştirir. Tüm renderer'lar tarafından kullanılır. (Daha az karakterli başka bir `escape`, `sitemaps.ts` içinde bulunur.)

#### `function safeSrc(src)` (özel)
`http:` veya `https:` ile başlayan ya da ilk `/`, `?` veya `#` karakterinden önce şeması olmayan (sitenin bir yolu) bir resim kaynağına izin verir. `javascript:` gibi diğer her şey `"#"` olur.

#### `function safeHref(href)` (özel)
`http(s):`, `mailto:`, `#`, `/`, `./`, `../` ile başlayan yollara ve `page` veya `page#x` gibi çıplak kelimelere izin verir. Diğer her şey `"#"` olur.

#### `const markdown` (özel)
`Marked` örneği. Özel renderer'lar:
- `html`: ham HTML'i kaçışlı (escaped) döndürür, böylece metin olarak görünür.
- `image`: her değeri kaçışlayarak `<img src alt title>` üretir. Yorum nedenini açıklar: varsayılan alt metni geldiği gibi yazıyordu ve içindeki bir tırnak niteliği (attribute) kapatıyor, geri kalanı `onerror` gibi nitelikler hâline geliyordu.
- `link`: iç token'ları `this.parser.parseInline` ile ayrıştırır ve güvenli bir href ile `<a href>` üretir.

#### `export function renderMarkdown(text)`
`markdown.parse(text, { async: false })` sonucunu string olarak döndürür. Eşzamanlıdır (synchronous). Çağıran: `app/[admin]/docs-editor.tsx` (önizleme). Not: bağlantılara `rel` veya `target` eklemez.

#### `export function renderInline(text)`
Tek satır için aynısı (`parseInline`), çevresinde paragraf olmadan: bir tablo hücresi, bir liste öğesi. Çağıran: `components/pages/article.tsx`.

### `frontend/src/lib/metrics.ts` — grafikler için tipler ve sayı biçimlendiriciler

#### `export type MetricSeries`
`{ resolution, span, points }`: sunucunun veya bir oyunun noktaları, `/api/admin/metrics` ve `/api/game/metrics` döndürdüğü şekilde; zamanlar saniye cinsindendir. `MetricPoint`, `components/metric-chart` içinden gelir.

#### `export type MetricRange`
`"1h" | "24h" | "7d" | "30d" | "90d"`.

#### `export function count(language)`
`Intl.NumberFormat` ile bir sayıyı kompakt biçimlendiren bir işlev döndürür (`notation: "compact"`, en fazla 1 ondalık), örneğin 1500 `1.5K` verir. Dikkat: bir biçimlendirici döndürür; `count("en")(1500)` diye çağırırsınız.

#### `export function milliseconds(value)`
1000 ve üstünde: bir ondalıklı saniye (`1.2 s`). Altında: 0 ile 10 arasındaysa (sınırlar hariç) bir ondalık (`3.5 ms`), değilse yuvarlanmış (`42 ms`).

#### `export function percent(value)`
0 ile 10 arasındaysa (sınırlar hariç) bir ondalık (`4.5%`), değilse yuvarlanmış (`87%`). 100 ile çarpmaz.

#### `export function bytes(value)`
TB'ye kadar 1024'e böler, birimler `B KB MB GB TB`. Sayı 10'un altındaysa ve birim bayt değilse bir ondalık (`1.5 KB`), değilse yuvarlanmış. Negatif değerler `B` olarak kalır.
Bunların çağıranları: yönetici metrikler sayfası ve birçok panel sayfası (kullanım, önbellek, etkinlik, loop'lar, depolama...).

### `frontend/src/lib/modules.ts` — modül ayarlarının seçenek listeleri

Panel, her oyun için bir "modüller" menüsü ve her biri için bir ayar sayfası gösterir. Bu dosya, id'lerin, etiketlerin ve yardım metinlerinin yaşadığı tek yerdir. Tipler (`ModuleMode`, `BrowserMode`, `ModuleEncryption`, `ModuleKeyExchange`, `ModuleToken`, `ModuleDelivery`, `DataAccess`, `RealtimeAccess`, `StorageAccess`) `@/lib/auth` içinden alınır, bu yüzden buradaki id'ler backend'in kabul ettikleriyle eşleşmelidir.

#### `export const moduleGroups`
Üç menü kısmı: `auth` (Auth), `storage` (Storage), `server` (Server). Bir modül, içinde bulunduğu grubu adlandırır.

#### `export const gameModules`
Bir oyunun menüsü. Her girdi: `id`, `label`, `path`, `group`, `deliveries` (hangi teslimat türlerini seçebileceği), isteğe bağlı `streams`, isteğe bağlı `httpOnly`. Bir yorum açıklar: akış yapan (dosyaların baytları) bir modül TCP veya UDP almaz; yalnızca HTTP olan bir modül bağlantı seçimi göstermez. Girdiler sırayla:
- `auth` Authentication, `/auth`, reliable ve reliable_unordered.
- `data` Player Data, `/data`.
- `realtime` Realtime Database, `/realtime`.
- `storage` Files, `/storage`, `streams: true`.
- `cache` Cache, `/cache`.
- `content` Content, `/content`, yalnızca `reliable`, `httpOnly: true`.
- `plugins` Plugins, `/plugins`.
- `loops` Loops, `/loops`, teslimat yok (boş liste).
- `rooms` Rooms, `/rooms`, boş.
- `worlds` Worlds, `/worlds`, boş.
- `mail` Mail, `/mail`, boş.
"Her yeni modül buraya bir satır ekler."

#### `export const modes`
Yardım metinleriyle bağlantı modları: `http`, `websocket`, `webtransport`, `tcp`, `udp`.

#### `export const browserModes`
Bir tarayıcının TCP/UDP yerine kullandığı şeyler (bunları açamaz): `webtransport` ve `websocket`.

#### `export const encryptions`
`chacha20_poly1305` (varsayılan, her yerde hızlı), `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv` (bir nonce tekrarlanırsa güvenli), `aes_128_gcm_siv`, `aria_256_gcm`.

#### `export const keyExchanges`
`tls` (anahtar TLS'in içinden gider), `ml_kem_512`, `ml_kem_768` (önerilen denge), `ml_kem_1024`.

#### `export const tokenTypes`
`opaque` (varsayılan, güvenli), `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`.

#### `export const deliveries`
`reliable`, `reliable_unordered`, `sequenced` (yalnızca en yeni sayılır), `unreliable`.

#### `export const dataAccess`
Player Data erişimi: `private`, `public`, `server` (oyuncu yalnızca okur; altın, sıralamalar için).

#### `export const realtimeAccess`
`public`, `players`, `shared`, `server`.

#### `export const storageAccess`
Files erişimi: `private`, `players`, `public`.

#### `export const authMethods`
`ready` bayrağı olan oturum açma yöntemleri: `email_password`, `google`, `guest`, şimdilik hepsi `ready: true`. Bir yorum, hazır olmayan yöntemlerin listede göründüğünü ama eklenemediğini söyler. `auth/sign-in-methods.tsx` tarafından kullanılır.
Bu dosyanın diğer kullanıcıları: `game-menu.tsx`, `module-settings.tsx`, `connection-settings.tsx`, `token-settings.tsx`, `data-settings.tsx`, `realtime-settings.tsx`, `storage-settings.tsx`, `file-browser.tsx` ve auth sayfası.

### `frontend/src/lib/pages/`: motor sayfaları, karşılaştırmalar ve rehberler

`/engines` (3), `/compare` (7) ve `/guides` (9) altındaki 19 sayfa. Yalnızca İngilizcedir, herkes için aynıdır ve yönetici tarafından düzenlenmez. Nasıl göründükleri `components/pages/` içindedir.

#### `index.ts`
`pages` listedir. Bir `PageInfo`'da `path`, `group`, `label` (bağlantının kısa yazısı), `title` (`<title>`'ın tamamı, en çok 60 harf), `heading`, `description` (120 ile 155 harf arası) ve `updated` bulunur. `pagePaths` yolların kümesi, `pageGroups` sırasıyla üç grup, `groupNames` iki dilde adlarıdır. `siteAddress` ve `docsAddress` aslının adresleridir. Canonical ve `llms.txt` her sunucuda onu gösterir, site haritası bu sayfaları yalnızca `siteAddress`'in kendisinde sayar. Bu dosyayı proxy her istekte kullanır, bu yüzden içine içerik konmaz.

#### `types.ts`
`PageContent` bir sayfanın ne söylediğidir: `answer`, `Block`'larıyla (metin, liste, adımlar, tablo ya da kod) `sections`, `questions`, `related` (listedeki yollar), `sources` ve başkalarına ait bilgi ve fiyatların okunduğu gün olan `checked`. `CodeLabel`, bir kod penceresinin alabileceği adlardır. Metinler, liste öğeleri, hücreler ve cevaplar tek satırlık Markdown'dır, kod olduğu gibi gösterilir.

#### `content/<slug>.ts` ve `content.ts`
Her sayfa için bir dosya ve yoldan içeriğe giden harita `pageContent`. Haritayı yalnızca `components/pages/article.tsx` içe alır. Ansekai'nin fiyatları ve limitleri bu metinlerde de sabit metin olarak geçer: onları elle, `pages/index.ts` içindeki `namedPlans` ile birlikte değiştirin. Admin tarafındaki Planlar sayfası, bir plan artık orada yazan fiyata satılmıyorsa bunu söyler.

#### `worlds.ts`
Her sayfanın kendine ait bir yeri vardır. Bir `World`'de geniş resminin adı (`scene`), ne gösterdiği (`alt`) ve ondan alınmış üç renk bulunur: gökyüzündeki başlık için `words`, `accent` (üstünde beyaz yazı durur, beyazın üstünde de yazı rengidir) ve `soft`. Üç alan isteğe bağlıdır:

- `choices`: bir karşılaştırmanın yakın resimleri, `ours` ve `theirs`; ikincisi sayfadaki sırayla.
- `flags`: resmin iki yanı vardır, solda duran Ansekai, sağda duran ötekidir. Sayfa iki adı da üstüne yazar.
- `view`: başlığı `before` olan bölümün üstünde duran tek bir yakın resim.

Yakın resim bir `View`'dır (`file` ve `alt`). Hiçbir resim iki sayfada durmaz, yalnızca başka bir sayfaya götüren kartlar o sayfanın yerini gösterir. Dosyalar `public/worlds/` içindedir: `<scene>.webp` 2400 piksel, `<scene>-small.webp` 1280 piksel genişliğindedir, `<scene>-phone.webp` dikeydir. Nereden geldiklerini `public/worlds/CREDITS.md` söyler.

`worldOf(path)` bir sayfanın dünyasını verir, onu `article.tsx` ve site haritası sorar. Dünyası olmayan bir sayfa hata fırlatır; derleme durur ve hangi yol olduğunu söyler.

### `frontend/src/lib/paddle.ts` — Paddle.js'i yükler ve olaylarını paylaşır

Paddle.js, Paddle'ın sayfada gösterilen ödeme ekranıdır (checkout). Kartı o alır, dolayısıyla hiçbir kart bu siteye veya backend'e ulaşmaz. Yalnızca Paddle'ın istediği gibi `https://cdn.paddle.com/paddle/v2/paddle.js` adresinden yüklenir ve bir kez başlatılır (initialize).

#### `export type CheckoutTotals`
Para biriminin birimlerinde `{ subtotal, tax, total }`.

#### `export type PaddleEvent`
`{ name?, data? }`; data içinde `currency_code`, `totals`, `recurring_totals` ve `items[].trial_period` (`{ interval, frequency }` veya null) olabilir. Toplamlar `checkout.loaded` ve `checkout.updated` olaylarından gelir.

#### `export type CheckoutOptions`
İki biçim. Birincisi: `items` (priceId, quantity), `customer` (id artı `countryCode` ve isteğe bağlı `postalCode` içeren adres), `customData`, `settings`. Müşteriyi backend oluşturur; sayfa ülkeyi ve posta kodunu verir, böylece Paddle doğrudan ödemede açılır. İkincisi: `transactionId` artı `settings`; backend'in işlemi zaten oluşturduğu bir bakiye yüklemesinde kullanılır (tutar ve müşteri işlemin içindedir).

#### `type Paddle` (özel) ve `declare global Window.Paddle`
Paddle nesnesinin kullanılan kısmını tanımlar: `Environment.set("sandbox"|"production")`, `Initialize({ token, eventCallback })`, `Checkout.open(options)`, `Checkout.close()`. `window.Paddle` isteğe bağlıdır.

#### `const scriptUrl`, `const listeners`, `let loading`
CDN adresi; olay dinleyicilerinin bir `Set`'i; ve önbelleğe alınmış promise (script bir kez yüklensin diye).

#### `export function loadPaddle(environment, token)`
Paddle nesnesinin bir promise'ini döndürür. `loading ??=` kullanır, böylece ikinci çağrı aynı promise'i döndürür (not: farklı token veya ortamla yapılan sonraki çağrılar yok sayılır). Önce sayfanın adresinden `?_ptxn=` parametresini çıkarır (`dropTransaction`): Paddle.js, orada yazan işlemi başlar başlamaz açar, yani başkasının ödemesini taşıyan bir bağlantı bir hesabın istediği checkout'un üstünde dururdu. Adımlar: `window.Paddle` zaten varsa `ready` çalıştırılır; yoksa `document.head`'e bir `<script async>` etiketi eklenir. `ready`, `window.Paddle` yoksa `Paddle.js didn't load` ile reddeder (reject), istenirse sandbox ortamını ayarlar, token ve her olayı tüm dinleyicilere ileten bir olay geri çağrısıyla `Initialize` çağırır, sonra çözer (resolve). Script hatasında `loading = null` yapılır (yeniden deneme mümkün olsun diye) ve reddeder. Yalnızca tarayıcıda. Çağıranlar: `checkout-form.tsx`, `balance-view.tsx`. `pay/pay-form.tsx` de çağırır. `paddle.test.ts` içinde test edilir.

#### `export function inlineCheckout(frame)`
Sayfanın içinde, `frame` sınıfını taşıyan öğede duran bir checkout'un ayarları. Orada kimse müşteriyi değiştiremez (`allowLogout: false`).

#### `export function onPaddleEvent(listener)`
Bir dinleyici ekler ve onu kaldıran bir işlev döndürür. Bir `useEffect` içinde kullanın ve kaldırıcıyı döndürün.

### `frontend/src/lib/ping.ts` — bu tarayıcıdan bir sunucuya ping ölçer

#### `const pingRounds`
`3`: bağlantıyı açan fazladan bir istekten sonra üç turun en iyisi.

#### `export async function timePing(probe)`
`probe` bir sunucu adresidir. `{probe}/api/network/ping` adresini bir kez çeker (sayılmaz, bağlantıyı açar), sonra `performance.now()` ile ölçerek 3 kez çeker. Ölçülen herhangi bir cevap OK değilse `null` döndürür. En küçük süreyi yuvarlanmış olarak, en az 1 (ms) olarak döndürür. Herhangi bir hata `null` döndürür. Yalnızca ağ yan etkisi vardır. Çağıranlar: `games-panel.tsx` ve `room-regions.tsx`. 5 tur ve medyan kullanan `use-regions.ts`'ten farklıdır.

#### `export function speedOf(ping)`
80 ms'nin altında `"fast"`, 180'in altında `"ok"`, aksi halde `"slow"`. Bir renk seçmek için kullanılır.

### `frontend/src/lib/plan-cards.ts` — açılış sayfasının kartları

Bir kartın adı ve fiyatı her zaman plandan gelir. Admin notu, düğmeyi ve özellikleri alan alan başka sözlerle yazabilir.

#### `cardsOf(words, plans, language)`
Bu planların kartları: `{ id, name, cents, featured, note, action, perks }`. Boş bir alan plandan yazılır, özellikler `perksOf` ile.

#### `editableWords(stored, plans, language)`, `sameName(one, other)`
Açılış sayfası editörünün üstünde çalıştığı şey: yalnızca adminin gerçekten yazdığı sözler, sonda da hiçbir planın adı olmayanlar. Sözler bir plana adıyla aittir, büyük küçük harf fark etmez.

Eski sürümler bir kartın tek sözü değişince bütün kartı saklıyordu; bu yüzden bizim sözlerimiz veritabanında admin yazmış gibi durabilir. `oldNotes`, `oldPerks`, `isOldAction` ve `areOldPerks` (özel) onları tanır ve boş sayar, yoksa bir kart eski sayılarda kalırdı.

### `frontend/src/lib/plans.ts` — planlar ve limitlerinden yazılan metinleri

Planlar sunucudan gelir, yalnızca ücretsiz olanın sabit bir id'si vardır (`freePlan`, `"solo"`). Hiçbir metin sunucuda olmayan bir sayı söylemez. Yalnızca bir tip içe aktaran saf fonksiyonlardır, bu yüzden `plans.test.ts` onları tek başına node ile sınar.

#### `type Plan`, `type PlanLimits`, `type OwnPlan`
`Plan`: `id`, `name`, iki dilde `note`, aylık `cents`, `featured`, `sold`, `limits`. `PlanLimits` içinde `games` ve `mailAccounts` için null, limit yok demektir. `OwnPlan`, bir hesabın kendi planı hakkında duyduğudur; artık kimse satın alamasa da.

#### `perksOf(plan, language, mails)`, `statsOf(plan)`
Bir karttaki satırlar, her limit için bir tane, İngilizce ya da Türkçe; `mails`, oyunların bizim bir adresimizi alabildiği yerde günlük mailleri ekler. `statsOf` aynısını sayılarla, ödeme sayfası için altı satırda verir.

#### `byPrice(plans)`, `planName(plans, id)`, `ownPlan(user, sold)`, `columnsFor(count)`
En ucuzu önce; bir planın adı, hiçbir planda yoksa id'si; bir hesabın planı limitleriyle, henüz `planInfo` ya da içindeki limitleri göndermeyen bir sunucudan da, o zaman sitenin listesinden gelirler; ve bir sırada kaç kartın durduğu, böylece iki ile sekiz arası plan yalnız bir kart bırakmaz.

#### `numberText`, `sizeText`, `dollarsText`, `runsText`
Sayılar, boyutlar (bir gigabayt bin megabayttır), dolarlar ve plugin çalıştırmaları, insanların okuduğu gibi, iki dilde.

### `frontend/src/lib/came-from.ts` — birinin hangi bağlantıyla geldiği

#### `export function cameFrom(): string`
Sitenin açıldığı adresteki etiket, `/?from=news` için `news`: a'dan z'ye harfler, rakamlar ve eksi işaretinden 1 ila 32 karakter, yoksa boş. İlki sayılır ve sayfanın bir değişkeninde kalır; böylece sitenin başka bir sayfasına tıklayınca kaybolmaz, sekmeyle birlikte gider. Tarayıcıya hiçbir şey yazılmaz. Kendi sekmesinde açılan bir sayfa, aynı sitenin bir sayfasıysa onu `document.referrer` içinde bulur. Kök layout'taki `components/site/remember-link.tsx` başta bir kez sorar, `auth-form.tsx` onu kayıtla ve Google yoluyla birlikte gönderir. `/` adresi `/login`'e giderken `proxy.ts` onu korur. Test: `came-from.test.ts`.

### `frontend/src/lib/return-to.ts` — bir oturum açmanın devam ettiği yer

Oturum açtıktan sonra site, kişiyi bir programın onay sayfasına (OAuth, bkz. `/connect`), bir game jam'in sayfasına ya da paneldeki game jam'lere yönlendirebilir. Yalnızca bunlara izin verilir, aksi halde bir bağlantı insanları herhangi bir sayfaya gönderebilirdi.

#### `export const returnKey`
`"ansekai-return"`: sessionStorage anahtarı.

#### `export function safeReturn(value)`
Değeri yalnızca tam olarak şunlardan biriyse döndürür, aksi halde `null`: UUID biçimli bir id ile `/connect?request=`, `?code=` olan ya da olmayan `/jam/<ad>`, `?jam=` ve `&code=` olan ya da olmayan `/dashboard/jams`. Ad ve kodun biçimleri `lib/jams.ts` içindedir. null/undefined'ı da işler. Çağıranlar: `login/page.tsx`, `auth-form.tsx`.

#### `export function invitation(value)`
Bir jam'in linkiyle gelen kayıt için böyle bir adresten jam'i ve kodunu çıkarır. Kod yoksa `null`.

#### `export function keptReturn()`
Tutulana bakar ve yerinde bırakır: Google'da başarısız olan bir giriş, adreste o olmadan geri gelir.

#### `export function takeReturn()`
Anahtarı `sessionStorage`'dan okur, `safeReturn` ile doğrular, anahtarı siler, değeri veya `null` döndürür. "Bir kez alınır". try/catch içine alınmıştır (depolama engellenmiş olabilir) ve hatada `null` döndürür. Yorum, oturum açma Google üzerinden gidip geri gelirken değerin sekmede tutulduğunu söyler. Çağıranlar: `auth-form.tsx`, `components/motion/return-after-sign-in.tsx`.

### `frontend/src/lib/site-data.ts` — resimler, grafik sayıları, kod örnekleri

Açılış sayfasının kodda tuttuğu şeyler (yönetici tarafından düzenlenemez). Kelimeler `landing.ts` içindedir.

#### `export const siteDescription`
İki cümlede Ansekai'nin ne olduğu: açılış sayfasının (`landing.ts`) ve kök yerleşimin varsayılan açıklaması, ilk cümlesi tek başına paylaşım resminde.

#### `export const pictureAlt` ve `export type Picture`
Her karakterin (`dragon`, `robot`, `mage`, `engineer`, `inkpop`) ne gösterdiği, İngilizce ve Türkçe; ekran okuyucular ve arama motorları için. Yöneticinin sözlerine değil resme aittir. Panel, çevresindeki yazılar gibi İngilizce olanları alır. Başlığın arkasındaki sahnelerin metinleri `hero.ts`'te, sayfa resimlerininki `pages/worlds.ts`'tedir.

#### `export const crew`
Dört karakter kartı: `picture` (alt metninin anahtarı), `/characters/*.webp` içinde resim yolu (dragon, robot, mage, engineer), genişlik 720, yükseklik 900 ve bir `tone` rengi. Kartların başlıkları ve metinleri `landing.ts`'in sözleridir (Action, Adventure, RPG, Survival). `app/page.tsx` (ve CSS'i) tarafından kullanılır.

#### `export const panelGames`
Panel resmi için oyuncu sayıları olan dört sahte oyun (Ashen Pact, Neon Drift 9, Hollow Keep, Orbit Tactics). Gerçek veri değildir.

#### `export const panelChart`
Panel resmindeki küçük grafik için 24 sayı (38'den 100'e çıkıp 66'ya inen).

#### `export const codeSamples`
İki sekme, `TypeScript` ve `Luau`, her biri `label` ve `code` ile. TypeScript olanı `createClient`, `auth.login`, `rooms.match("duel")`, `rooms.join`, `room.on("state")`, `room.input` kullanır. Luau olanı `ansekai.on("join")`, `ansekai.room.state.set/get`, `ansekai.on("message")`, `ansekai.history.raycast` (gecikme telafili), `ansekai.room.broadcast` kullanır. `components/site/code-tabs.tsx` tarafından gösterilir. Bunlar gösterim string'leridir; burada derlenmez veya test edilmez, bu yüzden gerçek SDK'dan ayrışabilirler (belirsiz: hiçbir test bunları bağlamaz).

### `frontend/src/lib/site-fetch.ts` — backend'e site ve yönetici durumunu sorar

Sayfaların yardımcılarından ayrı tutulmuştur: proxy (`proxy.ts`) bunu herhangi bir sayfadan önce çalıştırır ve onların başlıklarını okuyamaz. `server-only` import'u yoktur, bu yüzden Next'in sunucu tarafında her yerde çalışabilir.

#### `export type Site`
`/api/site` döndürdüğü şey: `setup` (ilk çalıştırma sihirbazı gerekir), `local` (istek, sunucunun çalıştığı makineden geldi), isteğe bağlı `setupToken` (kurulum `install.sh`'ın yazdığı kodu sorar), `language`, `public`, `landing`, `signIn`, `signUp`, `content` (saklanan açılış değişiklikleri), isteğe bağlı `hero` (`hero.ts` içindeki `SavedHero`: başlığın arkasındaki sahnelerin sırası ve gösterilenleri), `role` (`"main"` veya `"node"`; bir node'un sitesi yoktur, her sayfa eksiktir) ve isteğe bağlı `unlimited` (tüm limitler kalkmış, satın alınacak plan yok), `preRegistration` (bir kayıt, yöneticinin içeri aldığı bir istek bırakır), `planRequests` (hesaplar yöneticiden bir formla plan isteyebilir), `readyMail` (oyunlar oyuncularına bizim bir adresimizden yazabilir), `docsUrl` (boş olursa docs bağlantısını gizler), `legal` (satıcı bilgileri), `plans` (satılanlar; onlardan önceki bir sunucu hiçbir şey söylemez).

#### `export const backendUrl`
`process.env.ANSEKAI_BACKEND_URL` veya `http://127.0.0.1:4000`.

#### `export function backendHeaders(client)`
`client` (ziyaretçi adresi) ayarlıysa `x-ansekai-frontend` (`ANSEKAI_FRONTEND_SECRET` içindeki gizli değer, ayarlı değilse boş string) ve `x-ansekai-client` döndürür. `client` null ise `{}` döndürür. Yorum: backend, bir panel isteğinin adını verdiği ziyaretçiye yalnızca `install.sh`'in bu makine için yazdığı gizli değerle inanır; ziyaretçisi olmayan bir istek (`server.mjs` olmadan `next start` gibi) ikisini de göndermez ve yabancı sayılır, asla bu makine sayılmaz. Ayrıca `lib/auth.ts` ve `listing.ts` tarafından da içe aktarılır.

#### `export const fallbackSite`
`{ setup: true, local: false, language: "en", public: false, landing: false, signIn: false, signUp: false, content: {}, role: "main" }`. Backend'e ulaşılamadığında kullanılan kapalı site. Burada `setup: true` olduğuna dikkat.

#### `export async function fetchSite(client)`
`/api/site` adresine GET, önbelleksiz. OK değilse veya hata olursa: `fallbackSite`. Aksi halde `fallbackSite` ile JSON'u birleştirir (eksik alanlar kapalı kalsın diye) ve `language` değerini `isLanguage` ile denetler, değilse `"en"`. Kapalı bir site yabancıya yalnızca kapalı olduğunu söyler. Çağıranlar: `site.ts`, `proxy.ts`, `share-image/route.tsx`.

#### `export async function adminState(path, cookie, client)`
İstek `cookie`'si, `x-ansekai-admin: path` başlığı (gizli yönetici yolu) ve `backendHeaders` ile `/api/admin/state` adresine GET. `AdminState`, `LockedState` ya da herhangi bir başarısızlıkta `null` döndürür. "Yönetici tarafı yalnızca yolunu bilen yöneticiye cevap verir, diğer her şey eksik bir sayfadır." Çağıranlar: `proxy.ts` ve her yönetici sayfasının çizdiği sunucu bileşeni `[admin]/admin-page.tsx`.

#### `export type AdminState`, `export type LockedState`
`AdminState`: `Site` artı `adminPath`, `region`, `nodeName`, `nameLocked`, isteğe bağlı `heartbeatUrl`, `secondStep` (false: admin önce ikinci adımı kurar) ve `gate` (bu sunucu kodları soruyor mu). `plans` alanında yaşayan her plan vardır, artık kimsenin satın alamadıkları da. `LockedState`, admin tarafını henüz açmamış bir oturumun duyduğu her şeydir: `locked: true`, `needs` (`password`, `second` ve `mail`'den hangilerinin eksik olduğu), yalnızca ilk harfi görünen `email`, `language` ve `adminPath`.

#### `export type PaymentLink`, `export async function fetchPaymentLink(id, cookie, client)`
`/pay` sayfası için GET `/api/billing/link?id=`. Durum `open` (ortam, checkout'un token'ı, `o•••@example.com` biçiminde hesap ya da null, ve giriş yapmış olanın hesabı olup olmadığı ile), `paid`, `canceled`, `off` (ödemeler kapalı), `gone` (bu sitenin bir ödemesi değil) ya da `busy` (cevap yok ya da çok kişi soruyor) olur. Asla fırlatmaz. `site.ts` içindeki `getPaymentLink(id)` onu isteğin başlıklarıyla çağırır.

#### `export type NetworkMember`
Gossip'in (sunucular arası mesaj alışverişi) bir üyeden duyduğu şey: `name`, `role`, `region`, `joinedAt`, `status` (`alive`/`suspect`/`dead`/`unknown`), `lastSeen` (milisaniye, 0 hiç demek), `software` (çalıştırdığı build), `protocol` (`[number, number]` veya null; okuduğu biçimler; software ve protocol, üye söyleyene kadar boştur), `peerPort`, `update` (`{ deadline, rooms }` veya null: yeni bir sürüme geçen üye yeni oda almaz, mevcut odalar ms cinsinden son tarihe kadar biter), `signs` (ana sunucunun sertifikasının içine imzaladığı, kendine ait bir anahtarla imzalar; öncesinden bir üyede yalnızca gossip anahtarı vardır), `takesGames` (bölgesinin yeni oyunları onda açılır) ve `games` (orada kaç oyunun yaşadığı).

#### `export type PeerTransport`
`"http" | "tcp" | "quic"`.

#### `export type TransportCounts`
`{ calls, fellBack, averageUs }`: bu sunucunun diğer üyelere yaptığı çağrıların, başladığından beri her taşıma (transport) üzerinde yaptığı.

#### `export type NetworkInvite`
`{ id, name, expiresAt }`: hâlâ geçerli olan bir katılım kodu. Kodun kendisi yalnızca yapıldığında bir kez gösterilir.

#### `export type NetworkState`
`network`, `invites` (bir `NetworkInvite` listesi), `name`, `members`, `format` (ağın şu an konuştuğu), `newestFormat` (her üye okusaydı bu build'in konuşabileceği), `transport`, `transports` (taşıma başına `TransportCounts` kaydı).

#### `export async function adminNetwork(path, cookie, client)`
`adminState` ile aynı, ancak `/api/admin/network` adresine GET yapar, `NetworkState` veya `null` döndürür. Çağıran: `[admin]/network/page.tsx`.

### `frontend/src/lib/site.ts` — `fetchSite`'ın sayfa tarafı sürümü

`import "server-only"` ile başlar, bu yüzden bunu içe aktaran bir istemci bileşeni derlemeyi bozar. `site-fetch.ts` içinden `fallbackSite`, `fetchSite` ve `Site`'ı yeniden dışa aktarır.

#### `export async function getSite()`
`next/headers` içindeki `headers()` ile `x-ansekai-client` başlığını okur (özel sunucu tarafından konur) ve `fetchSite` çağırır. Çoğu sayfa ve layout tarafından kullanılır.

#### `export async function siteOrigin()`
`originOf(await headers())`: sitenin açıldığı adres.

#### `export function originOf(list)`
`proto://host` oluşturur. Host sırasıyla `x-forwarded-host`, yoksa `host`, yoksa `localhost:3000`'dir. Protokol `x-forwarded-proto`, yoksa host yerel görünüyorsa (`localhost`, `127.`, `[::1]` veya bir IPv4 sayısıyla başlıyorsa) `http`, aksi halde `https`'tir. `share-image/route.tsx` tarafından doğrudan kullanılır (bir `Headers` nesnesi vardır). Paylaşılan bir kart gibi sayfadan çıkan bağlantılar tam origin ister.
Tuzak: "yerel" regex'i her düz IPv4 adresini yerel sayar, bu yüzden yalnızca IP'li herkese açık bir site, proxy `x-forwarded-proto` ayarlamazsa `http` alır.

### `frontend/src/lib/sitemaps.ts` — elle yazılmış site haritaları

Next yalnızca düz site haritaları üretir, bu yüzden dizin ve parçaları elle yazılır.

#### `export function xml(body)`
XML başlık satırı artı `body`, `Content-Type: application/xml; charset=utf-8` ve `Cache-Control: public, max-age=60` ile bir `Response` döndürür.

#### `export function escape(text)`
XML için `& < > "` karakterlerini kaçışlar (kesme işaretini değil).

#### `export const sitemapParts`
`["pages", "jams", "legal"]` (salt okunur demet, tuple); dizin her parçayı adlandırır, `jams` parçasını yalnızca açılış sayfasında bir game jam varken.

#### `export type SitemapPart`
Bu adların birleşimi (union).
Çağıranlar: `app/sitemap.xml/route.ts` (dizin) ve `app/sitemaps/[name]/route.ts` (parçalar).

### `frontend/src/lib/starter-code.ts` — yeni bir betiğin başlangıç hâli

Bir oyun sahibi yeni bir plugin, loop veya oda şablonu yaptığında editörü doldurmak için kullanılan string'ler.

#### `export function pluginStarter(name)`
`ansekai.rpc("<name>", function(ctx, params) ... end)` kaydeden, `ctx.player` değerini log'layan ve `{ ok = true }` döndüren Luau döndürür. En üstteki yorum nasıl çağrılacağını söyler: `ansekai.plugins.call("<name>", { ... })`. Ad, iki plugin'in aynı işlevi sunmasını engeller. Ad olduğu gibi, kaçışsız konur (tırnak içeren bir ad Luau'yu bozar; ad kuralları (belirsiz: burada denetlenmez)). Çağıran: `plugins/plugin-list.tsx`.

#### `export const loopStarter`
`ansekai.start(function(ctx) ... end)` (`ctx.rate` log'lar) ve `ansekai.tick(function(ctx, seconds) ... end)` içeren Luau; ayrıca loop durana kadar tick'ler arasında kalan bir sayaç değişkeni. Çağıran: `loops/loop-list.tsx`.

#### `export const roomStarter`
Bir oda için Luau: `scores` tablosu (oda başına bir kopya), `ansekai.on("join")`, `ansekai.on("message")`, `ansekai.on("leave")` işleyicileri (handler) ve boş bir `ansekai.tick`. `ansekai.room.broadcast` kullanır. Çağıran: `rooms/room-list.tsx`.

### `frontend/src/lib/use-regions.ts` — React hook'u: ağın bölgeleri ve bu tarayıcının ping'leri

`"use client"` işaretlidir. `components/site/network-status.tsx`, `server-browser.tsx` ve benzerleri tarafından kullanılır.

#### `type Region` (özel)
Sunucunun söylediği şekliyle `{ name, servers, healthy, probe }`. `probe`, o bölgenin ping atılacak bir sunucusudur; `null` bu sitenin kendi sunucusu demektir (yorum, boşun bu sitenin sunucusu olduğunu söyler; kod bu durumda ölçmeyi atlar ve ping'i null bırakır).

#### `export type MeasuredRegion`
`Region` artı `ping` ve `jitter` (ikisi de `number | null`).

#### `const rounds`
`5`.

#### `async function measure(probe)` (özel)
`{probe}/api/network/ping` adresini art arda en fazla 5 kez çeker, her birini zamanlar. OK olmayan bir cevap veya hata döngüyü durdurur. Birden fazla süre varsa ilki atılır (bağlantıyı da açar). `ping`, kalanların medyanıdır, yuvarlanmış; `jitter`, komşu süreler arasındaki mutlak farkların ortalamasıdır, yuvarlanmış (yalnızca bir süre varsa null). Hiç süre yoksa `{ null, null }` verir.
Örnek: ilk süre atıldıktan sonraki süreler `[20, 24, 22, 26]`: medyan 23, farklar 4, 2, 4, jitter 3.

#### `let regions`, `let listed` (modül değişkenleri)
Önbelleğe alınmış promise'ler: "Bütün sayfa için bir kez sorulur, bölgeleri gösteren her kısım cevabı paylaşır". Sayfa ömrü boyunca yaşarlar (yeniden yükleme olmadıkça asla yenilenmezler).

#### `function list()` (özel)
`/api/site/regions` adresine GET (önbelleksiz), `body.regions` alır, `ping: null, jitter: null` ekler. Herhangi bir hatada `[]` ile çözülür.

#### `function measured()` (özel)
`list()` alır, her bölgeyi paralel ölçer (`Promise.all`; `probe === null` olan bölgeler null sonuç alır) ve ping'e göre artan sıralar, `null` en sonda (`Infinity`).

#### `export function useRegions()`
`MeasuredRegion[] | null` döndürür. Hiçbir şey gelmemişken null. Mount olunca ikisini de başlatır: liste gelince, hâlâ boşsa state'i ayarlar (böylece adlar önce görünür), ölçüm bitince sıralanmış ölçülmüş listeyi ayarlar. Bir `gone` bayrağı, unmount sonrası state ayarlanmasını önler. Yan etkiler: ağ çağrıları, sayfa yüklemesi başına bir kez. Sınır durumu: başarısızlıklar null değil boş dizi üretir, bu yüzden arayüz "bölge yok" durumunu ele almalıdır.

### `frontend/src/lib/world-file.ts` — bir dünyanın dosyasını okur ve yazar

Dünya dosyası `docs/worlds.md` içinde anlatılır: dört harf `AWLD`, bir biçim numarası, gövdelerin ve hareketli nesnelerin JSON'u, sonra ikili (binary) veri. Sunucu dosyayı saklamadan önce her sayıyı zaten denetlemiştir, bu yüzden bu kod onu yalnızca çizmek için okur ve derin doğrulama yapmaz.

#### `export type WorldShape`
Şunlardan biri: `box` (`halfExtents`), `sphere` (`radius`), `capsule` veya `cylinder` (`radius`, `halfHeight`), `convex` (`points` Float32Array), `mesh` (`vertices` Float32Array, `indices` Uint32Array), `heightfield` (`size`, `scale`, `samples` Float32Array).

#### `export type WorldBody`
`name`, isteğe bağlı `motion` (`"dynamic"` veya `"kinematic"`; hareketsiz bir gövdede yoktur), isteğe bağlı `key`, isteğe bağlı `mass` (hareketli bir nesnenin kilogramı), `position` (3 sayı), `rotation` (4 sayılık quaternion), `shape`.

#### `type Part` (özel)
`{ offset, count }`: ikili verinin JSON'dan sonra nerede durduğu.

#### `export function readWorld(buffer)`
Okunan düzen: bayt 0-3 sihirli sayı (magic) `AWLD`, bayt 4-7 little-endian uint32 olarak biçim numarası (1 olmalı), bayt 8-11 JSON boyutu, sonra JSON metni, sonra 4'ün katına dolgu (padding), sonra ikili veri. Tampon 12 bayttan kısaysa, magic yanlışsa veya biçim 1 değilse `not the file of a world` fırlatır. JSON'u ayrıştırır, veri başlangıcını `ceil((12 + size) / 4) * 4` olarak bulur ve iki özel okuyucuya sahiptir: `floats(part, per)` ve `indices(part)`. Dizilerin ofset ne olursa olsun hizalı olması için `buffer.slice` ile kopyalar. `document.bodies` ve `document.objects` okur (eksikse yok demektir; `motion` olmayan nesneler `"dynamic"` olur). Her şekil tipli biçime çevrilir: convex `points` okur (her biri 3 float), mesh `vertices` (3 float) ve `indices` (uint32) okur, heightfield `samples` okur (her biri 1 float); diğer şekiller olduğu gibi geçer. Sonuç: önce hareketsiz gövdeler, sonra hareketli nesneler. `name` varsayılanı `""`, `rotation` varsayılanı `[0, 0, 0, 1]`.
Sınır durumu: bozuk JSON `JSON.parse`'tan fırlatır; eksik bir `bodies` listesi fırlatır (`document.bodies` varsayılan olmadan yayılır). Çağıranlar: `world-scene.tsx` ve `world-editor.tsx`.

#### `export function writeWorld(bodies)`
Panel editörünün kaydettiği şekilde ilkellerden (primitive) oluşan bir dosya yapar: ikili veri yok, yani JSON içeriğin tamamıdır. Hareketsiz gövdeler `bodies` içine, `motion` olan gövdeler `key`, `motion` ve `mass` (varsayılan 1) ile `objects` içine gider. `source: { engine: "panel" }` ekler. Dosya `AWLD`, biçim 1 (little endian), JSON uzunluğu, JSON, 4'ün katına kadar sıfır baytlarla doldurulmuş şekildedir. Bir `Uint8Array` döndürür. Çağıran: `world-editor.tsx`. Not: yalnızca ilkel şekiller anlamlıdır; convex, mesh ve heightfield gövdeleri ikili verileri olmadan yazılırdı (tipli dizileri Part biçimine serileşmez), bu yüzden editör yalnızca ilkelleri tutmalıdır (belirsiz: kod bunu zorunlu kılmaz).

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `legalVersion` | `"2026-12-29"` | Yasal metindeki son değişikliğin günü; backend her kabulle aynısını saklar |
| `backendUrl` | env `ANSEKAI_BACKEND_URL`, varsayılan `http://127.0.0.1:4000` | Next sunucusunun backend ile nerede konuştuğu |
| `ANSEKAI_FRONTEND_SECRET` | env, varsayılan boş | Backend ziyaretçi adresine inansın diye `x-ansekai-frontend` olarak gönderilen gizli değer |
| `fallbackSite` | kapalı site | Backend'e ulaşılamadığında kullanılır |
| `pingRounds` (ping.ts) | 3 | Bir ısınma isteğinden sonra ölçülen tur sayısı |
| `rounds` (use-regions.ts) | 5 | Bölge başına tur; ilki atılır; medyan ping'dir |
| `speedOf` limitleri | 80 ms, 180 ms | fast, ok, slow |
| `returnKey` | `"ansekai-return"` | Oturum açma sonrası dönüş için sessionStorage anahtarı |
| dönüş desenleri | `^/connect\?request=[0-9a-f-]{36}$`, `?code=` olan ya da olmayan `/jam/<ad>`, `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams` | Bir oturum açmanın dönebileceği tek sayfalar |
| `scriptUrl` (paddle.ts) | `https://cdn.paddle.com/paddle/v2/paddle.js` | Paddle.js'in yüklendiği tek yer |
| Dünya dosyası biçimi | magic `AWLD`, sürüm 1, little endian, 4 bayta hizalı veri | Bkz. `readWorld` ve `writeWorld` |
| `sitemapParts` | `pages`, `jams`, `legal` | Site haritası dizininin parçaları |
| Site haritası önbelleği | `public, max-age=60` | Bir dakika |
| `legalPaths` | `/terms`, `/privacy`, `/refunds` | Yasal sayfa URL'leri |
| Arama motorları için sayfalarda anılan planlar | Studio `$49`, Live `$299` | `pages/index.ts` içindeki `namedPlans`, sabit fiyatın durduğu tek yer |

## Isıran şeyler

- Varsayılan olarak kapalı. Backend'e ulaşılamazsa `fetchSite` kapalı bir site döndürür (`setup: true`, herkese açık değil). Yedeği açık bir siteye çevirmeyin.
- `client` null olduğunda `backendHeaders` hiçbir şey göndermez. Başlığı olmayan sayfalar (örneğin `server.mjs` olmadan `next start`), aynı makinede bile olsalar backend için yabancıdır.
- `site.ts` `server-only`'dir. İstemci bileşenleri yalnızca `site-fetch.ts` tiplerini içe aktarmalıdır (tip import'ları sorun değil) ve asla `getSite` çağırmamalıdır.
- `merge` yalnızca varsayılanın anahtarlarını gezer. Varsayılanda olmayan bir alan okuma sırasında kaybolur. Yeni bir bölüm her iki dilin varsayılanına, `LandingContent`'e ve `sectionOrder`'a eklenmelidir.
- Diziler (`steps`, `items`, `plans`, `perks`, `engines.items`...) saklanmış bir dizi tarafından bütün olarak değiştirilir. Bir varsayılan listeye öğe eklerseniz, o listeyi düzenlemiş bir site onu görmez.
- Bir öğe farklıysa `changedFrom` bütün diziyi kaydeder. Bir varsayılan diziyi iyileştirdikten sonra, ona dokunmuş siteler eskisini korur.
- İngilizce ve Türkçe, `landing.ts` ve `legal.ts` içinde iki ayrı kopyadır. Anlamca eşit ve yapıca aynı tutun.
- Planlar, fiyatlar ve limitler sunucudan gelir. Yalnızca `pages/content/` içindeki metinler bazılarını sabit metin olarak anar, onları hiçbir şey güncellemez.
- Planlardan önceki bir sunucu `site.plans` ve `planInfo` göndermez: o zaman listeler boştur, hiçbir sayfa buna takılmamalıdır.
- Yasal metni `legalVersion`'ı (ve backend'in kopyasını) değiştirmeden değiştirmek, kabullerin yanlış sürümü kaydetmesi demektir.
- `loadPaddle` ilk çağrıyı önbelleğe alır. Başka bir token veya ortamla yapılan ikinci çağrı, ilkinin Paddle nesnesini alır.
- `markdown.ts` katı kalmalıdır: ham HTML kaçışlı, `safeSrc` ve `safeHref` izin listeleri (allow-list). Bunları gevşetmek docs'ta betik enjeksiyonuna (script injection) yol açar.
- `starter-code.ts` içindeki `pluginStarter`, adı doğrudan Luau metnine koyar.
- `use-regions.ts` modül değişkenlerinde önbellekler. Ping'ler sayfa yeniden yüklenene kadar yenilenmez. Başarısız bir liste de `[]` olarak önbelleğe alınır.
- `readWorld` ikili veriyi `slice` ile kopyalar; büyük mesh'lerde bu belleği kısa süreliğine ikiye katlar.
- `pages/worlds.ts`: bir `view`'ın `before` değeri bir bölümün başlığıyla harfi harfine aynı olmalıdır, yoksa yakın resim mesaj vermeden atlanır.
- `modules.ts` id'leri, backend'in ve `lib/auth.ts` tiplerinin kabul ettiği id'lere eşit olmalıdır; bir yazım hatası yalnızca tipin kullanıldığı yerde tip hatasıdır.

## Nasıl değiştirilir

1. Açılış sayfasında bir kelimeyi ekleyin veya değiştirin: `landing.ts` içinde hem `english` hem `turkish` içindeki alanı düzenleyin. Yeni bir alan eklemek için onu `LandingContent` tipine ve iki varsayılana ekleyin, sonra `app/page.tsx` içinde (veya bir bileşende) çizin. Yönetici düzenlemeleri bunu `merge` ile alır; yönetici editörü `admin-panel.tsx` için bir forma ihtiyaç duyabilir.
2. Yeni bir açılış bölümü ekleyin: anahtarı `LandingContent`'e, bir `visible` bayrağı, `english` ve `turkish` içindeki varsayılanları, id'yi `sectionOrder`'a ekleyin ve `app/page.tsx` içinde `content.<section>.visible` ile korunmuş şekilde çizin. Resimleri veya sayıları metne değil `site-data.ts` içine koyun.
3. Oyun menüsüne yeni bir modül ekleyin: `modules.ts` içindeki `gameModules`'e bir satır ekleyin (id, label, path, group, deliveries ve gerekirse `streams` veya `httpOnly`), `app/dashboard/games/[gameId]/<path>` altına eşleşen sayfayı ekleyin ve id'nin `lib/auth.ts` tiplerinde ve backend'de var olduğundan emin olun. Yeni seçenek listeleri varsa (erişim seviyeleri vb.), buraya dışa aktarılan bir dizi ekleyin.
4. Yasal metni değiştirin: `legal.ts` içinde iki dili de düzenleyin, `legalVersion`'ı bugünün tarihine yükseltin ve backend'deki aynı sürümü değiştirin. Yalnızca beş yer tutucuyu kullanın: `{name}`, `{address}`, `{email}`, `{country}`, `{site}`.
5. Bir motor sayfası, karşılaştırma ya da rehber ekleyin: `pages/content/<slug>.ts` yazın, onu `pages/content.ts` içindeki haritaya ve `pages/index.ts` içindeki listeye ekleyin, `pages/worlds.ts` içinde bir dünya ve `public/worlds/` içinde onun üç dosyasını verin. Dünya eksikse derleme durur. Rota, site haritası, `llms.txt` ve alttaki bağlantılar listeden gelir.
6. Yeni bir site haritası parçası ekleyin: adını `sitemaps.ts` içindeki `sitemapParts`'a ekleyin, sonra `app/sitemaps/[name]/route.ts` içinde ele alın ve `app/sitemap.xml/route.ts` içinde listeleyin.
7. Yeni bir betiğin başlangıç hâlini değiştirin: `starter-code.ts` içinde `pluginStarter`, `loopStarter` veya `roomStarter`'ı düzenleyin. Önce Luau API adlarını sunucunun Luau API'siyle karşılaştırın.
