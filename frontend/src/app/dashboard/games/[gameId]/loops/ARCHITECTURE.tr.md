# Mimari: dashboard game loops (tarayıcı tarafı)

English version: [ARCHITECTURE.md](ARCHITECTURE.md). Fonksiyon fonksiyon ayrıntılar: [guide/tr/frontend-dashboard-game-loops](../../../../../../../guide/tr/frontend-dashboard-game-loops/part-1.md). İndeks: [README](../../../../../../../guide/tr/frontend-dashboard-game-loops/README.md).

## Nedir

Ansekai oyun panelinin iki ekranı (Next.js App Router, React). **Loop**, sunucunun **tick rate** ile tekrar tekrar çalıştırdığı Luau kodudur. Bu sayfalar loop'ları listeler, oluşturur, düzenler, yayınlar, başlatır, durdurur, test eder ve siler. Loop mantığı burada yok: `/api/game/...` çağrılır ve backend'in (**main**, yani **Tsunagi** io_uring ağ motoru üzerine kurulu merkezi C++ sunucu) cevabı gösterilir. **Kumi** görsel betik sistemidir; grafiği `ScriptArea` içinde Luau'ya derlenir.

## Parçalar ve nasıl konuşurlar

```
 page.tsx (server)  ----gameId---->  loop-list.tsx (client)  --kullanır--> loop-state.tsx
   getGame() / redirect                 LoopList                            tipler, LoopState,
                                        |  router.push(editor)              monthlyCost, megabytes
                                        v                                        ^
 [loopId]/page.tsx (server) --gameId,loopId--> [loopId]/loop-editor.tsx (client) -+
   Suspense, key={loopId}                       LoopEditor
                                                 |-- ScriptArea (../../script-area.tsx)
                                                 |-- ConfirmDialog, timeAgo (@/lib)
 iki client dosyası --fetch--> /api/game/* --(next.config.ts rewrite)--> backend loops.cpp
```

| Parça | Tür | İşi |
|---|---|---|
| `page.tsx` | server | `getGame` ile oyun erişimini kontrol eder, başlığı gösterir, `LoopList` çizer |
| `loop-list.tsx` | client | listeyi yoklar, start/stop, loglar, oluşturma penceresi |
| `loop-state.tsx` | ortak (`"use client"` yok, hook yok) | tipler ve saf gösterim yardımcıları |
| `[loopId]/page.tsx` | server | params okur, `LoopEditor`'ı `Suspense` içinde çizer |
| `[loopId]/loop-editor.tsx` | client | düzenle, save, publish, test, rate, start, stop, rollback, delete |

Burada CSS dosyası yok. Stiller `../game.module.css` içinden gelir (`loopState`, `loopOn`, `loopFailed`, `loopStats`, `lightConsole`, `codeError` gibi sınıflar).

## Ana veri akışları

Düzenleyicinin ilk yüklemesi ve 2 saniyelik yoklama:

```
mount --0 ms--> load()  GET /api/game/loop?id=&loopId=
   OK değil --> router.replace(liste), null döner
   OK       --> loop, plan, price kaydedilir
                (sadece ilk seferde) text.current, drawn.current (readGraph), drawing, startGraph, start
   sonra setInterval(load, 2000)   // yoklama text, drawn, start'a dokunmaz
```

Publish:

```
Publish tıkla -> act() pending'i açar
   save()    POST loops/save    {source, graph}   (sonucu yok sayılır)
   POST loops/publish
     OK    -> notice ("Published..." / "...the running loop moved to this code.")
     hata  -> code_error metni veya genel metin
   load()  -> sayılar ve sürümler yenilenir
```

Listede start/stop ve oluşturma:

```
Start/Stop kartı -> POST loops/start|stop -> load()   (hata -> eşlenen problem metni)
New loop formu   -> POST loops/create {name, tickRate, source: loopStarter}
                      OK + id -> pencere kapanır, name temizlenir, router.push(editor)
                      hata    -> problems[code]
```

Test: `POST loops/test`, yalnızca düzenleyici metni gider (grafik yok, kayıt yok). Backend bir start ve bir tick çalıştırır, her değişikliği geri alır.

## Durum ve nerede yaşar

- **Yalnızca tarayıcı belleği.** React state (`loop`, `plan`, `price`, `loops`, `logs`, `notice`, `problem`, `pending`, `changed`, `asking`, `result`, `drawing`, `start`, `startGraph`, form alanları). İki ref, `text` ve `drawn`, canlı düzenleyici metnini ve grafiği tutar; yazarken sayfa yeniden çizilmez.
- **Burada veritabanı ve dosya yok.** Loop'lar, sürümler, loglar ve plan backend'de yaşar. `localStorage` kullanılmaz.
- Kaydedilmemiş değişiklikler (`changed`) sekme kapanırsa kaybolur (bu dosyalarda uyarı kodu yok).

## Thread'ler ve kilitler

Tarayıcı bu kodu tek thread'de çalıştırır, yani kilit yok. Eşzamanlılık sadece async istekler arasındadır:

- Yoklama zamanlayıcıları (`setTimeout` 0 ms sonra `setInterval` 2000 ms) ve her effect için bir `AbortController`. Temizlikte zamanlayıcılar silinir, fetch iptal edilir.
- Bir yoklama, bir eylemden sonra bitebilir. Her eylem sonunda `load()` çağırır, en yeni cevap kazanır. (unclear: sıra kontrolü yok, yavaş eski bir yoklama sonradan gelebilir.)
- `pending`, eylem sürerken düğmeleri kapatır, çift tıklamayı önler. Listedeki `switchLoop` ve silme akışı `pending` kullanmaz.

## Nasıl bozulur, nasıl toparlanır

- Liste yüklenemezse: `failed` "Couldn't load the loops. Try again." gösterir; sonraki yoklama tekrar dener. `AbortError` yok sayılır.
- Düzenleyici yüklemesi OK değilse (silinmiş, erişim yok): listeye yönlendirir.
- `act()` içinde ağ hatası: "Can't reach the server. Check your connection." Sonra düğmeler geri gelir.
- `switchLoop` ve `remove` ağ hataları için try/catch kullanmaz; `remove` silme reddedilirse hiçbir şey göstermez.
- Backend hata kodları `problems` içinde metne çevrilir (liste kopyası yedi kod, düzenleyici kopyası üç kod). Bilinmeyen kod: "Couldn't do that. Try again." `code_error` betiğin derleme/kontrol metnini taşır.
- Bileşen kaldırılınca yoklama kendiliğinden durur.

## Güvenlik sınırları

- Her şey için backend'e güvenir: yetki, plan sınırları, isim kuralları, loop sayısı (oyun başına 50), çalışan sınırı. Sayfalar yalnızca URL'deki `gameId` ve `loopId`'yi iletir.
- Liste sayfası erişimi sunucuda `getGame` ile kontrol eder ve yönlendirir. Düzenleyici sayfası etmez; backend'in `/api/game/loop` isteğini reddetmesine güvenir.
- Çerez/oturum tarayıcı tarafından aynı origin'e `/api/...` (rewrite) giderken gönderilir. Burada token işlenmez.
- Sunucu metinleri (`code_error`, loglar, `lastError`) React metni olarak (kaçışlı) çizilir, HTML olarak değil.
- İsim alanında `maxLength` 64, tick alanında `min`/`max` vardır; bunlar kolaylık kontrolüdür, backend tekrar kontrol eder.

## Performans sınırları

- Açık her ekran için 2 saniyede bir GET, her eylemde bir tane daha. Liste her seferinde tüm loop'ları ve logları döndürür (bu modülde sayfalama yok).
- Log satırları anahtar olarak dizi indeksini kullanır.
- Bellek fiyat tahmini `monthlyCost` ondalık MB (1e6) ve 30 günlük ay (`minutesInMonth` = 43200) kullanır.

## Nasıl test edilir

- Bu klasör için frontend birim veya arayüz testi yok (bulunamadı).
- Bu sayfaların çağırdığı backend route'ları `Ansekai/backend/tests/e2e` içindeki e2e takımıyla sınanır: `server_code.py` (create, save, publish, start, stop, detay, loglar, plan sınırları, physics loop), `kumi.py` (Kumi loop'u publish olur), `soak.py` (loop başlatma), `billing.py` ve `website.py` (kilitli oyunlarda `loops/create` 423 döner).

## Nasıl eklenir veya değiştirilir

1. **Yeni tick rate düğmesi:** sayıyı `[loopId]/loop-editor.tsx` içindeki `rates` dizisine ekle. `plan.maxTickRate` üstünde kapalı olur. Backend kabul etmeli.
2. **Yeni backend hata metni:** `code: "metin"` satırını `loop-list.tsx` ve/veya `[loopId]/loop-editor.tsx` içindeki `problems` tablosuna ekle (iki tablo ayrıdır).
3. **Düzenleyicide yeni eylem (örneğin Duplicate):** önce backend route'u ekle, sonra "Run" kartına `send("duplicate", {}, "Duplicated.")` çağıran bir düğme koy. `send` pending, hata ve yenilemeyi halleder.
4. **Kartlara yeni istatistik:** alanı `loop-state.tsx` içindeki `LoopStats`'a ekle, sonra `loop-list.tsx` ve `loop-editor.tsx` istatistik listelerine `<div><dt>..</dt><dd>..</dd></div>` ekle.
5. **Maliyet tahminini değiştir:** `loop-state.tsx` içinde `monthlyCost` ve `minutesInMonth`. Fiyat backend'den gelir (`dollarsPerMegabyteMinute`).
6. **Loop JSON'una yeni alan:** `LoopSummary`'yi (veya düzenleyicide `Loop`'u) genişlet, sonra çiz. `loop-state.tsx`'i hook'suz tut.
7. İlk yükleme kodunu (`text`, `drawn`, `start`) `load` içine **taşıma**; yoklama kullanıcının yazdığını siler.
8. **Yeni ekran:** `page.tsx` olan bir klasör ekle; menüde görünecekse modülü `lib/modules.ts`'e ekle.
