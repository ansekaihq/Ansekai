# ARCHITECTURE: küçük bileşenler (billing, legal, motion, pages, ui, world)

Sembol ayrıntıları: [part-1.md](../../../guide/tr/frontend-components-small/part-1.md). Dizin: [README](../../../guide/tr/frontend-components-small/README.md). İngilizce: [ARCHITECTURE-small.md](ARCHITECTURE-small.md).

## Parçalar ve nasıl konuşurlar

`frontend/src/components` altında altı klasör. Birbirlerini pek içe aktarmazlar. Tek bağlar şunlar: `SideMenu`, `Arrow` kullanır; `Select`, `SmoothScroll` tekerleğine karışmasın diye `data-lenis-prevent` koyar; `ColorPicker`, `lib/color` ile hesaplar ve düğmesinin çevresindeki en yakın `data-panel`'in yanına açılır; `IrisTransition` ile `irisNavigate` bir window olayıyla konuşur; `ScrollWorld`, `ParticleStage`'e bir ref verir, o da `buildField` çağırır; `Article`, `Slider`, `Fold` ve `PageLinks` kullanır.

```
app/layout.tsx -> CookieNotice, IrisTransition, SmoothScroll
dashboard/layout -> ReturnAfterSignIn
açılış sayfası -> ScrollWorld -> ParticleStage -> buildField (particle-field.ts)
               -> Reveal, TiltCard
terms/privacy/refunds -> LegalPage, legalMetadata
engines|compare|guides/[slug] -> Article, articleMetadata, articleSlugs -> lib/pages (liste, içerik, dünyalar)
                                 Article -> Slider, Fold, PageLinks
açılış sayfasının altı -> PageLinks
login, checkout, balance -> LegalLinks
hesap + oyun ayarları -> SpendLimit
birçok sayfa -> ui/*
içi boşken oyuncular, kayıtlı veri, deploy key'ler -> Empty
```

## Veri akışları

Iris sayfa değişimi:

```
click <a href="/x"> -> IrisTransition click işleyicisi
  -> leave(): mürekkep büyür (closeMs 480) -> router.push(href)
  -> pathname değişir -> ikinci effect: mürekkep boşalır (openMs 560)
irisNavigate("/x") -> window olayı "ansekai:iris" -> request işleyicisi
  -> leave() -> router.replace + router.refresh
güvenlik: yeni sayfa gelmezse stuckMs 8000 mürekkebi temizler
```

Küre:

```
scroll/resize -> ScrollWorld.measure -> progress ref (0..1), --dark değişkeni, stop durumu
progress ref -> ParticleStage.draw (her karede) -> uFall/uDisk/uGlobe/uTurn uniform'ları
              -> GPU vertex shader: yağmur -> disk -> küre
```

Harcama limiti:

```
girdi ya da hızlı tutar -> save(cents) -> POST /api/billing/limit | /game-limit
  -> body.overage yerel durumun yerine geçer | hata kodu -> mesaj
Try again (overage.unpaid > overage.takenBack) -> retry() -> POST /api/billing/retry -> body.overage
```

Motor sayfası, karşılaştırma ya da rehber (`pages/article.tsx`, yalnızca derlemede çalışan server component):

```
lib/pages: liste + içerik + dünya (resimler ve renkler)
  -> başlık çubuğu | üstünde başlığıyla geniş resim | cevap
  -> Choices ("Choose ... when")  -> her tarafın resmiyle Slider + her biri için bir kâğıt
  -> geri kalan her bölüm için Part -> Piece (metin, liste, adımlar, tablo, kod), yakın resim adını verdiği bölümün üstünde
  -> sorular | ilgili sayfalar | kaynaklarla Fold | PageLinks
  -> aynı soruları taşıyan JSON-LD
tarayıcı: Slider (yüzde olarak cuts) ve Fold (yükseklik), geri kalan her şey düz HTML
```

Yasal sayfa: server component; `lib` içinden `getSite()`, `siteOrigin()`, `legalText(...)` okur.

## Durum ve nerede durduğu

- Yalnızca bellek (React state, ref): `SpendLimit` (`overage`, `text`, `pending`, `message`), `Select` (`open`, `active`, `place`), `ColorPicker` (`open`, `place`, `hsv`, `typed`; rengin kendisi çağırandadır), `Reveal` (`visible`), `ScrollWorld` (`stop`, progress ref), `IrisTransition` ref'leri (`closed`, `stuck`, `pointer`), `Slider` (`cuts`, `held` ve `touched` ref'leri), `Fold` (süren animasyon, öğedeki `data-closing`).
- Tarayıcı depolaması: `localStorage` anahtarı `ansekai-cookie-notice` (çerez bildirimi görüldü). `lib/return-to` kaydedilen dönüş adresini tutar (anahtar `ansekai-return`); `ReturnAfterSignIn` onu tüketir.
- Veritabanı: burada yok. Harcama limitini billing rotalarının arkasındaki backend saklar.
- Dosyalar: yok.
- GPU: küre buffer'ları ve renderer; `ParticleStage` içindeki `stop` ile serbest bırakılır.

## İş parçacıkları ve kilitler

Tek tarayıcı iş parçacığı, kilit yok. Zamanlayıcılar (iris ve çerez bildiriminde `setTimeout`), `requestAnimationFrame` döngüleri (SmoothScroll, ParticleStage, Slider'ın ilk sallanışı), gözlemciler (`IntersectionObserver`, `ResizeObserver` ve SmoothScroll içinde bir `MutationObserver`). Her effect, bağlantı kalkınca zamanlayıcısını, karesini, dinleyicisini ya da gözlemcisini temizler. Yasal sayfa Node sunucusunda çalışır ve `getSite()` ile `siteOrigin()` çağrılarını birlikte bekler.

## Hata ve toparlanma

- `SpendLimit`: kötü girdi `invalid_limit` gösterir; sunucu hataları `problems` ile eşlenir; ağ hatası bağlantı mesajı gösterir; `pending` her zaman false ile biter.
- `CookieNotice`: engellenmiş `localStorage` yakalanır; bildirim sonraki ziyarette yine görünür.
- `IrisTransition`: `stuckMs` zamanlayıcısı siyah ekranı önler.
- `ParticleStage`: WebGL yoksa küre yok, sayfa çalışır.
- `ColorPicker`: damlalığı olmayan bir tarayıcıda onun düğmesi görünmez. Henüz renk olmayan bir kod hiçbir şeyi değiştirmez.
- `lib/pages` sayfaları: betik olmadan da bütün metin oradadır. O zaman `Slider` resimlerini eşit parçalarla gösterir, `Fold` düz bir `details` olur.
- İçeriği ya da dünyası olmayan bir sayfa derlemeyi durdurur.
- `Reveal` ve motion parçaları: azaltılmış harekette son hal gösterilir.
- `LegalPage`: node üzerinde bulunamadı döndürür.
- `ConfirmDialog`, bağlı kalırsa yeniden açılmaz (hiçbir çağıranın bunu yapıp yapmadığı belli değil: unclear).

## Güvenlik sınırları

- `SpendLimit` istemci kontrolleri yalnızca rahatlık içindir; gerçek limite sunucu karar verir.
- `AppMark`, `dangerouslySetInnerHTML` kullanır, ama yalnızca `lib/known-apps` içindeki sabit SVG ile; programın verdiği `logo`, `referrerPolicy="no-referrer"` ile düz bir `<img>` içine girer.
- `Article`, metinlerini `renderInline` üzerinden `dangerouslySetInnerHTML` ile sayfaya koyar: bunlar deponun sabitleridir, içlerindeki ham HTML metin olarak görünür. Ona asla bir yöneticinin ya da ziyaretçinin sözlerini vermeyin.
- `LegalLinks`, bağlantıları `target="_blank"` ve `rel="noopener"` ile açar; yalnızca bilinen belirteçler bağlantı olur.
- `IrisTransition`, `/` ile başlamayan ve `/api` bağlantılarını yok sayar.
- `ReturnAfterSignIn`, `takeReturn()` adresine gider (doğrulama `lib/return-to` içindedir; burada belli değil: unclear).

## Başarım sınırları

- Küre 110000 noktadır; yalnızca bölüm bir ekran uzaktayken kurulur (`rootMargin: "100% 0px"`); piksel oranı 1.75 ile sınırlı; ekran dışındayken kare döngüsü durur.
- `TiltCard` CSS değişkenleri yazar, her harekette React yeniden çizimi yok.
- `ScrollWorld` ilerleme için ref kullanır, state yalnızca durak değişince değişir.
- `Select` listesini, `ColorPicker` panelini portal ile `document.body` içine çizer; açık bir `<dialog>` içindeki `Select` onun içine çizer.
- `lib/pages` sayfaları sunucuya proxy'nin sorusundan başka bir işe mal olmaz. Geniş resimleri üç boyda gelir, uyanı yüksek öncelikle istenir; yakın resimler Next'in optimizer'ından geçer ve yaklaşınca yüklenir.

## Testler

Bu bileşenleri kapsayan test dosyası yok. Frontend `npm test` yalnızca `src/lib` testlerini ve admin tarafına bir bakışı çalıştırır. `SpendLimit` arkasındaki billing rotaları `backend/tests/e2e/billing.py` içinde sınanır (`/limit`, `/game-limit`, `/retry`). Bileşenler lint ve elle kontrolle denenir.

## Nasıl eklenir ya da değiştirilir

1. Yeni hızlı limit: `billing/spend-limit.tsx` içinde `kAccountSteps` ya da `kGameSteps` (sent).
2. Yeni menü simgesi: `ui/side-menu.tsx` içindeki `icons` nesnesine ekleyin; `game-menu.tsx` ya da `admin-panel.tsx` içinde `icon` olarak kullanın.
3. Yeni yasal belge: `lib/legal` içinde `LegalDocument`, `legalPaths` ve metin; `legal/legal-page.tsx` içinde `names`; `legal/legal-links.tsx` içinde belirteç; yeni `app/<name>/page.tsx`.
4. Yeni bilinen uygulama işareti: `lib/known-apps.ts` içindeki `apps` listesine ekleyin.
5. Küre: şekil ve renkler `buildField` ve shader'larda; zamanlama `ParticleStage.draw` (`ramp`) ve `scroll-world.tsx` içindeki `cuts`; durak sayısı = `cuts.length + 1` kalsın.
6. Motor sayfası, karşılaştırma ya da rehber: yalnızca içerik ve bir dünya, [lib](../lib/ARCHITECTURE.tr.md)'e bakın. Yeni bir blok türü `lib/pages/types.ts` içindeki `Block`'a ve `pages/article.tsx` içindeki `Piece`'e girer.
7. Sitenin alt kısmı: `PageLinks`. Listenin yeni sayfaları orada kendiliğinden yer alır.
8. Iris hızı: `closeMs`, `openMs` ve CSS süreleri birlikte.
9. Yeni hareket kodu `prefers-reduced-motion` değerine uymalı. Yeni kontrol: `ui` içinde bir `.tsx` ve bir `.module.css`, uygun `aria` rolüyle.
10. Boş olabilen bir liste: bir simge, oraya ne geleceği ve sonraki adımla `Empty`. `action` düz bir düğme ya da bağlantıdır, görünümü `empty.module.css`'ten gelir.
