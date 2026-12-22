# frontend-dashboard-game-down — bölüm 1: "oyun kapalı" sayfası

## Bu bölüm nedir

Ansekai bir oyun backend'idir (arka uç). Bir oyun bir *node* üzerinde yaşar (bir bölgedeki sunucu). *Main*, oyunların ve hesapların listesini tutan merkezi sunucudur. Panel (dashboard web sitesi, `Ansekai/frontend` içinde, Next.js ile yazılmıştır) main ile konuşur.

Bu bölüm tek bir küçük sayfadır: `/dashboard/games/<gameId>/down`. Kullanıcının oyununu tutan node cevap vermediğinde kullanıcının gördüğü sayfadır. Kullanıcıya neler olduğunu anlatır ve bir "Try again" (Tekrar dene) düğmesi sunar. Oyunun kendisine dokunmaz. Yalnızca main'den oyun listesini okur.

İki mesaj vardır:
- Oyun **pending** (beklemede): yeni oluşturulmuş ve node'u henüz kabul etmemiştir. Main iki dakika boyunca denemeye devam eder. Sonrasında oyun silinir ve kullanıcı onu yeniden oluşturabilir.
- Oyun **down** (kapalı): node eskiden çalışıyordu ama cevap vermeyi bıraktı. Hiçbir şey kaybolmaz; node geri geldiğinde sayfalar da geri gelir.

## Baştan sona nasıl çalışır

```
user opens /dashboard/games/<id>/...  (any game page)
   -> page calls getGame(id)  (frontend/src/lib/auth.ts)
   -> main answers 503 (node does not answer / game not taken yet)
   -> getGame calls redirect("/dashboard/games/<id>/down")
   -> DownPage renders -> Down (inside Suspense)
        -> getGames()  (main: GET /api/games, uses the list, not the node)
        -> find game by id; not found -> redirect("/dashboard")
        -> show name, region, and the pending or down card
   -> user clicks "Try again" -> link to /dashboard/games/<id>
        -> if the node is back, the real page opens; if not, redirect here again
```

Bu route'u çağıran tek yer `lib/auth.ts` içindeki `getGame`'dir (HTTP 503 gelince buraya yönlendirir). "Try again" bağlantısı oyun sayfasına geri döner; döngü böyle oluşur.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/down/page.tsx` — sayfanın kendisi (server component, sunucu bileşeni)

Bir Next.js server component dosyasıdır. `Link`, `redirect`, `Suspense`, `getGames` yardımcısını ve ortak stil dosyası `../game.module.css`'i (oyun sayfalarının CSS modülü) içe aktarır. Burada hiçbir şey client component (istemci bileşeni) değildir; state (durum) yok, tarayıcı kodu yok.

#### `metadata` (dışa aktarılan sabit)
Next.js sayfa metadata'sı. Tarayıcı sekmesi başlığını "Game · Ansekai" yapar. Next.js'in kendisi okur.

#### `Down({ params })` (özel async fonksiyon bileşeni)
- Parametre: `params`, `{ gameId: string }` değerinin Promise'i (Next.js route parametrelerini Promise olarak verir, bu yüzden önce `await` edilir).
- Oyunları `getGames()` ile okur ve `id` değeri `gameId`'ye eşit olanı bulur.
- Neden `getGame` değil de `getGames`: koddaki bir yorum, oyun listesinin main'de durduğunu, bu yüzden oyunun node'u cevap vermese bile bu sayfanın açıldığını söyler. `getGame` yine bu sayfaya yönlendirirdi (döngü).
- Oyun listede yoksa (yanlış id, pending süresi dolduktan sonra oyunun silinmesi veya oyunun başka bir hesaba ait olması) `redirect("/dashboard")` çağrılır.
- Aksi halde şunları çizer: oyun adıyla bir `h1` (`styles.title`), bölgeyle bir `p` (`styles.subtitle`) ve bir kart `div` (`styles.downCard`, ekran okuyucular duyursun diye `role="status"`).
- Kartın içinde, `game.pending` değerine göre:
  - `true`: kalın "This game is still opening." ve bölgedeki sunucunun henüz cevap vermediğini, Ansekai'nin iki dakika boyunca denemeye devam ettiğini, sonra oyunun silindiğini ve yeniden oluşturulabileceğini söyleyen bir metin.
  - `false`: kalın "This node has a problem, we are working on it." ve bölgedeki sunucunun cevap vermeyi bıraktığını, oyundan hiçbir şeyin kaybolmadığını, sayfalarının sunucuyla birlikte geri geleceğini söyleyen bir metin.
- `button` sınıflı, "Try again" metinli, `/dashboard/games/<id>` adresine giden bir `Link`.
- Yan etkiler: main'e tek bir ağ isteği (`getGames` içinde, `cache: "no-store"`, yani asla önbelleğe alınmaz). Veritabanı yok, dosya yok.
- Uç durumlar: main OK (2xx değil) cevap vermezse `getGames` bir Error fırlatır; bu durumda Next.js hata sayfası görünür. `game.down` alanı `Game` tipinde vardır ama bu sayfa onu okumaz: bu sayfaya ulaşan ve pending olmayan her oyun "down" olarak anlatılır (belirsiz: main, buraya ulaşan bir oyun için `down: false` gönderir mi; sayfa bunu kontrol etmez).
- "İki dakika" sayısı metnin içinde yazılıdır, bir sabitten okunmaz. Main'in gerçekte yaptığıyla uyuşmalıdır (belirsiz: bu bölümde main kodu okunmadı).

#### `DownPage({ params })` (varsayılan dışa aktarım)
- Next.js'in çağırdığı gerçek sayfa. `PageProps<"/dashboard/games/[gameId]/down">` tipi, typed routes (tipli route'lar) için Next.js'in ürettiği bir tiptir.
- `Down`'u `<Suspense fallback={null}>` içine sarar. `Down` veri beklediği için Suspense, Next.js'in sayfayı akış halinde (stream) göndermesini sağlar; beklerken hiçbir şey gösterilmez (fallback `null`).
- Çağıran: yalnızca Next.js router'ı.

### İlgili stiller (`../game.module.css` içinde, bu klasörde değil)
- `.downCard`: grid kart, en fazla 34rem genişlik, yuvarlak köşeli, `var(--card)` arka plan.
- `.downCard b`: kırmızı kalın başlık, `::before` ile çizilmiş kırmızı bir nokta.
- `.downCard p`: daha yumuşak metin rengi (`var(--ink-soft)`).
- `.title` ve `.subtitle` ortak oyun sayfası başlık stilleridir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `metadata.title` | "Game · Ansekai" | Sekme başlığı |
| Pending bekleme süresi (yalnızca metin) | iki dakika | Kullanıcıya söylenen süre; yeniden denemeyi main yapar |
| Oyun yokken yönlendirme | `/dashboard` | Id kullanıcının listesinde yoksa gidilen yer |
| Try again hedefi | `/dashboard/games/<id>` | Normal oyun sayfası |
| `getGames` içindeki `cache` | `no-store` | Liste her seferinde yeniden çekilir |

## Dikkat edilecek tuzaklar

- Bu sayfada asla `getGame` kullanma. 503'te `/down`'a yönlendirir, yani sonsuz döngü olur. `getGames` kullan (yalnızca main tarafından sunulur).
- "İki dakika" metni sabit yazılmış bir string'dir. Main yeniden deneme süresini değiştirirse metni de değiştir.
- `game.down` burada kullanılmaz; mesajı yalnızca `game.pending` seçer.
- Eksik bir oyun sessizce dashboard'a yönlendirir; kullanıcıya hiçbir açıklama yapılmaz.
- `params` bir Promise'tir; `await` unutulursa sayfa bozulur.

## Nasıl değiştirilir

1. Metni değiştirmek için `down/page.tsx` içinde `Down`'un içindeki string'leri düzenle. JSX'teki kesme işaretleri için `&apos;` kaçışlarını koru.
2. Görünümü değiştirmek için `frontend/src/app/dashboard/games/[gameId]/game.module.css` içindeki `.downCard` kurallarını düzenle.
3. Üçüncü bir durum göstermek için (örneğin "locked", kilitli): `frontend/src/lib/auth.ts` içindeki `Game` tipine bir alan ekle (ve main'den gönder), sonra `Down` içine bir dal (branch) daha ekle.
4. Kullanıcıları başka bir yerden buraya yönlendirmek için: `lib/auth.ts` içindeki `getGame`'in yaptığı gibi `redirect(`/dashboard/games/${encodeURIComponent(id)}/down`)` çağır.
