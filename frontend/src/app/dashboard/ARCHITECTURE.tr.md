# Mimari: dashboard kökü

Fonksiyon ayrıntısı: [part-1.md](../../../../guide/tr/frontend-dashboard-root/part-1.md). Dizin: [README.md](../../../../guide/tr/frontend-dashboard-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

- `layout.tsx` (server): kabuk. Üç async bileşen `Chrome`, `HeldNotice`, `PlanNotice`; her biri `<Suspense>` içinde.
- `page.tsx` (server): `Overview` kullanıcıyı, oyunları ve bölgeleri yükler; karşılama, `GamesPanel` ve plan kartını çizer.
- `games-panel.tsx` (client): liste ve oluşturma kutusu. Tüm veriyi prop olarak alır.
- `dashboard-nav.tsx` (client): bağlantılar, `usePathname` ile geçerli sayfayı işaretler.
- `sign-out-button.tsx` (client): logout POST eder, sonra `irisNavigate("/")`.
- `dashboard.module.css`: hepsinin stilleri.

```
GET /dashboard
 DashboardLayout
   header: Logo, Suspense(Chrome -> DashboardNav, avatar link, SignOutButton)
   main:   Suspense(HeldNotice, PlanNotice), children = DashboardPage -> Suspense(Overview)
   ReturnAfterSignIn (client; sessionStorage'dan takeReturn(), location.replace)
 Overview: getCurrentUser -- yoksa --> redirect("/login")
           Promise.all(getGames, getRegions) -> GamesPanel prop'ları
```

## Veri akışları

Oyun oluşturma:

```
"Create game" tık -> open(): formu sıfırla, bölge seç, showModal(), her bölge için timePing(probe)
submit -> POST /api/games {name, region?}
   ok    -> dialog.close(), router.refresh() -> server component'ler yeniden çalışır -> yeni liste
   hata  -> errorMessages[code] veya defaultError
   throw -> "Can't reach the server. Check your connection."
```

Çıkış: `SignOutButton` -> POST `/api/auth/logout` -> (finally) `irisNavigate("/")` -> `ansekai:iris` olayı -> iris geçişi -> `router.replace` + `router.refresh()`.

## Durum ve nerede durur

- Bellek (tarayıcı): `GamesPanel` içinde `name`, `region`, `error`, `pending`, `pings`, dialog ref. `SignOutButton` içinde `pending`.
- Veritabanı: burada yok. Hesaplar ve oyunlar main'de durur; bu modül onları `@/lib/auth` ile okur.
- Dosya / tarayıcı depolaması: yalnızca `takeReturn()` üzerinden `sessionStorage` (kayıtlı dönüş adresi, bir kez okunur ve silinir).
- Önbellek yok: `getCurrentUser`, `/api/auth/me` adresini `cache: "no-store"` ile çeker; bu yüzden tek sayfa yüklemesi onu birkaç kez çağırabilir (`Chrome`, `HeldNotice`, `PlanNotice`, `Overview`).

## Thread ve kilitler

Yok. Server component'ler istek başına çalışır; client component'ler tarayıcının tek thread'inde çalışır. `open()` içindeki ping'ler beklenmeden eşzamanlı çalışır ve her biri sonucunu kendi `pings` kaydına yazar.

## Nasıl bozulur, nasıl toparlanır

- Kullanıcı yok: `Overview`, `/login`'e yönlendirir; bantlar ve avatar bir şey çizmez.
- Main non-OK dönerse `getGames()` hata fırlatır (unclear: hangi error boundary yakalar; bu klasörde yok). `getRegions()` hata olursa boş liste döner ve yalnızca yeni oyun kabul eden bir sunucusu olan bölgeleri verir; cevabındaki `open: false` hiç olmadığını söyler, o zaman panel düğmenin yerine bunu yazar.
- Oyun oluşturma hataları kutuda gösterilir, kullanıcı tekrar dener. `pending` her zaman sıfırlanır.
- Logout, istek başarısız olsa bile sayfadan çıkar.
- `pending` durumundaki oyun, sonraki bir yenilemeye kadar öyle kalır (burada polling yok).

## Güvenlik sınırları

- Güvenir: ziyaretçinin cookie'si main'e gider; kullanıcının kim olduğuna main karar verir. `getCurrentUser` verisi yalnızca gösterim için kullanılır.
- Bu modülde kontrol: yalnızca arayüz ipuçları (`full` oyun limiti, `maxLength` 60, kapalı bölgelerin devre dışı olması). İsim, limit ve bölge kurallarını sunucu uygular.
- Avatar, cookie arkasındaki bir adresin düz `<img>` etiketidir. API'den gelen metni React çizer (kaçışlı).
- Admin bağlantısı yalnızca `adminPath` varsa görünür; gerçek koruma başka yerde (unclear: bu modülde değil).

## Performans sınırları

Yavaş kısımlar `<Suspense>` içindedir, böylece kabuk önce akar. Asıl maliyet tekrarlanan `/api/auth/me` çağrılarıdır. Bölge başına ping: `@/lib/ping` içinde bir ısınma ve 3 tur. Liste sayfalamasız tamamen çizilir.

## Testler

(unclear: bu klasör için arama ile test dosyası bulunamadı; `*.test.*` ve `*.spec.*` içinde dashboard'u anan eşleşme yok.)

## Nasıl eklenir / değiştirilir

1. Gezinme bağlantısı: `dashboard-nav.tsx` içindeki `links` listesine ekle, etiketi `@/lib/i18n` içindeki `dashboard`'a (İngilizce ve Türkçe) ekle, rota klasörünü oluştur.
2. Oyun oluşturma hatası: kodu `games-panel.tsx` içindeki `errorMessages`'a ekle; backend `{ error: "code" }` dönmeli.
3. Bant: `layout.tsx` içinde `PlanNotice` gibi yeni bir async bileşen yaz, kelimeleri `@/lib/i18n`'e ekle, `DashboardLayout` içindeki `<Suspense>`'e koy.
4. Plan kartı: `page.tsx` içindeki `Overview`'u düzenle; isim ve fiyat `@/lib/plans` içindeki `ownPlan(user)`'dan gelir, o da kullanıcının `planInfo`'sudur.
5. Kutuya alan: state, input, `submit` içinde JSON gövdesine alan ve backend işlemesini ekle.
