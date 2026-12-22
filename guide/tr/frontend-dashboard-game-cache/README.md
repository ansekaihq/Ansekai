# frontend-dashboard-game-cache

## Bu modül nedir

Ansekai bir oyun backend platformudur. Web paneli ("dashboard") `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Panelde her oyunun modülleri vardır (cache, storage, rooms gibi özellikler). Bu modül, bir oyunun **Cache** özelliğinin panel sayfasıdır. Adresi `/dashboard/games/<gameId>/cache`.

Cache, oyunun hızlı ama kalıcı olması gerekmeyen değerlerini tutar. Sunucu yeniden başlarsa boşalır. İki katmanı vardır: bellek ve disk (disk kısmı hesabın bulut kayıtlarının içinde yaşar). Sayfa, oyunun her ikisinden ne kadar kullandığını gösterir, sahibin cache'i boşaltmasını sağlar ve sadece bu oyun için daha küçük bir disk sınırı koymasını sağlar.

Sadece iki dosyadan oluşur. Kendisi veri tutmaz: tüm sayılar backend'den gelir.

## Sistemde nerede durur

```
tarayıcı
  |  sayfayı açar
  v
Next.js (frontend)  page.tsx  ->  cache-panel.tsx (istemci)
  |  fetch /api/game/cache ...   (Next, /api/* isteklerini backend'e yönlendirir: frontend/next.config.ts)
  v
backend (C++)  backend/src/cache/routes.cpp
  panel_usage / panel_settings / panel_clear
```

- Onu çağıranlar: Next.js yönlendiricisi (sayfa) ve giriş yapmış oyun sahibi (panel).
- Çağırdıkları: `@/lib/auth` içinden `getGame`, `../module-settings` içinden `ModuleSettings`, `@/components/ui/confirm-dialog` içinden `ConfirmDialog`, `@/lib/format` içinden `bytes`, `../game.module.css` stilleri ve üç backend route'u.

## Dosyalar

| Dosya | Ne tutar | Ayrıntı |
|---|---|---|
| `frontend/src/app/dashboard/games/[gameId]/cache/page.tsx` | Sunucu sayfası: `metadata`, `Cache`, `CachePage`. Oyunun var olduğunu kontrol eder, başlığı ve ayar düğmesini çizer. | [part-1.md](part-1.md#dosyalar) |
| `frontend/src/app/dashboard/games/[gameId]/cache/cache-panel.tsx` | İstemci bileşeni `CachePanel`, `type CacheUsage`, sabitler `refreshMs`, `megabyte`. Yoklama, boşaltma düğmesi, disk sınırı kaydırıcısı. | [part-1.md](part-1.md#dosyalar) |
| `frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.tr.md` | Parçaların nasıl bir araya geldiği, hata ve test notları. | [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.tr.md) |

Her şey tek bir bölüm dosyasında: [part-1.md](part-1.md).

## Temel kavramlar

- **Modül**: panelde bir oyunun tek bir özelliği (burada `cache`).
- **Sunucu bileşeni / istemci bileşeni**: `page.tsx` sunucuda çalışır; `cache-panel.tsx` (`"use client"`) tarayıcıda çalışır ve yoklama yapar.
- **Yoklama (polling)**: panel her `refreshMs` = 5000 ms'de backend'e kullanımı sorar.
- **İki katman**: bellek ve disk. Her anahtarın katmanını oyun seçer.
- **Oyun başına disk sınırı**: plandan daha küçük bir sınır. Daha küçüğünü kaydetmek, oyunun diskteki en eski anahtarlarını hemen siler.
- **`maxDisk`**: backend'e giden bayt değeri; `null` planın tamamını kullan demektir.
- **`limit` state'i**: kaydırıcı oynarken megabayt; `null` sunucu değerini izler.
- **MB ondalık**: `megabyte` = 1.000.000.

## Yeni başlayan için okuma sırası

1. Bu README, genel resmi görmek için.
2. [part-1.md](part-1.md), "Baştan sona nasıl çalışır" bölümü.
3. `page.tsx` (kısa), sonra `cache-panel.tsx`.
4. Hata durumları ve değişiklik tarifleri için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/cache/ARCHITECTURE.tr.md).
5. Backend tarafı: `backend/src/cache/routes.cpp` (bu modülün kapsamında değil).
