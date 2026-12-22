# ARCHITECTURE: "oyun kapalı" sayfası

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Sembol ayrıntıları: `Ansekai/guide/tr/frontend-dashboard-game-down/part-1.md`.

## Parçalar

Ansekai: oyun backend'i. Node: oyunu tutan, bir bölgedeki sunucu. Main: hesapları ve oyun listesini tutan merkez. Panel: bu Next.js dashboard.

- `page.tsx`: `metadata`, özel async server component `Down`, varsayılan export `DownPage` (`Down`'u `Suspense fallback={null}` içine sarar).
- `../game.module.css`: ortak stiller (`.downCard` vb.).
- `frontend/src/lib/auth.ts`: `getGames` (burada okunur), `getGame` (yönlendiren tek yer), `Game` tipi (`down`, `pending`, `name`, `region`, `id`).

## Veri akışı

```
any game page -> getGame(id) -> main /api/game?id=..  -> 503
   -> redirect(/dashboard/games/<id>/down)
   -> DownPage -> Suspense -> Down
        -> await params -> getGames() -> main GET /api/games (no-store)
        -> oyun yok -> redirect(/dashboard)
        -> game.pending ? "still opening" kartı : "node has a problem" kartı
   -> Try again (Link) -> /dashboard/games/<id> -> (hâlâ 503 ise döngü)
```

## Durum (state)

Yok. İstemci durumu, veritabanı, dosya, cache (`no-store`) yok. Her istekte main'in listesinden yeniden kurulur.

## Thread ve kilitler

Bu modülde yok. Next.js server component olarak çizer; `Suspense` sadece akışa izin verir.

## Hata ve toparlanma

- Main OK dönmezse: `getGames` hata fırlatır, Next.js hata sayfası görünür.
- Oyun listede yoksa (yanlış id, pending süresi dolup silinmiş, başka hesap): sessizce `/dashboard`'a yönlendirir.
- Node dönünce: kullanıcı "Try again"e basar, gerçek sayfa açılır. Otomatik yoklama yok.

## Güvenlik

- Main'e ve `lib/auth.ts` içindeki `backendRequest`'in eklediği oturum başlıklarına güvenir. Hangi oyunun hangi hesaba ait olduğuna main karar verir; sayfa sadece o listede id arar, yani başka hesabın oyununu gösteremez.
- Metin sabit JSX'tir (React `game.name` ve `game.region`'ı kaçırır).
- `getGame` içindeki yönlendirme id'ye `encodeURIComponent` uygular.

## Performans

Her çizimde main'e tek istek, hiç cache yok. (unclear: main'in gecikmesi ve limitleri bu modülün dışında.)

## Testler

(unclear: frontend'de bu sayfa için test dosyası bulunamadı; "/down" araması dışında başka yerde aranmadı.)

## Nasıl eklenir / değiştirilir

1. Yazı: `Down` içindeki metinleri düzenle. JSX'te `&apos;` kalsın.
2. Görünüm: `../game.module.css` içinde `.downCard`.
3. Yeni durum (örneğin "locked"): `lib/auth.ts`'te `Game`'e alan ekle, main'den gönder, `Down`'a dal ekle.
4. Başka yerden buraya yönlendirmek: `redirect(`/dashboard/games/${encodeURIComponent(id)}/down`)`.
5. Burada asla `getGame` çağırma (sonsuz döngü). "İki dakika" metni sabit yazılmıştır ve main ile uyumlu olmalı (unclear: main'in gerçek değeri kontrol edilmedi).
