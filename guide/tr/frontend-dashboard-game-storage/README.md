# frontend-dashboard-game-storage (modül dizini)

## Nedir

Ansekai bir oyun backend'idir. Paneli (Next.js + React ile yazılmış web kontrol ekranı) bir oyun geliştiricisinin oyununu yönetmesini sağlar. Bu modül, bir oyunun **Storage sekmesidir**: `/dashboard/games/[gameId]/storage`. Storage dosya modülüdür. Oyunun tuttuğu her dosyanın, dosya yaşadığı sürece değişmeyen bir id'si vardır. Baytları gerçekten tutan şey Kura'dır (nesne deposu). Bu modül sadece onun önündeki ekrandır: küçük bir dosya yöneticisi (klasörler, yükleme, yeniden adlandırma, taşıma, değiştirme, silme, bağlantılar) ve dosya kurallarının olduğu bir ayar çekmecesi.

Klasör: `Ansekai/frontend/src/app/dashboard/games/[gameId]/storage/` (üç dosya, kendi CSS'i yok; stiller `../game.module.css` içinden gelir).

## Sistemde nerede durur

- Onu çağıran: Next.js yönlendiricisi (`/dashboard/games/[gameId]/storage` rotası).
- O çağırır: `@/lib/auth` içinden `getGame`, ortak `ModuleSettings` çekmecesi (`../module-settings`), yardımcılar (`ConfirmDialog`, `Select`, `bytes`, `timeAgo`, `toneOf`, `storageAccess`).
- Ağ: panelin kendi `/api/game/storage/*` ve `/api/game/ticket` rotaları (`next.config.ts` içindeki rewrite ile backend'e gider) ve yükleme baytları için oyunun home'u (oyunu çalıştıran node sunucu), kısa ömürlü bir ticket ile.
- Terimler: main = merkez sunucu; node/home = oyunu çalıştıran sunucu; ticket = tarayıcının home ile doğrudan konuşmasını sağlayan 5 dakikalık jeton.

## Dosya -> ne tutar -> bölüm

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `page.tsx` | sunucu sayfası: oyunu yükler, başlık, ayar düğmesi, tarayıcı; `metadata`, `Storage`, `StoragePage` | [part-1](part-1.md#dosyalar) |
| `storage-settings.tsx` | "Files" sekmeli ayar çekmecesi: `FileRules`, `StorageSettings`, `megabyte`, `roadNames`, `fileRoads` | [part-1](part-1.md#dosyalar) |
| `file-browser.tsx` | dosya yöneticisi: tipler, yardımcılar (`kindOf`, `parentOf`, `cleanFolder`, `closeOnBackdrop`, `send`), `useHome`, `FileDetail`, `FolderDialog`, `FileBrowser`, `Files` | [part-1](part-1.md#dosyalar) |

Sınırlar ve varsayılanlar: [part-1, Ayarlar, sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar). Tuzaklar: [part-1, Dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler). Tarifler: [part-1, Nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Tasarım: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/storage/ARCHITECTURE.tr.md).

## Anahtar kavramlar

- Dosya id'si: dosyanın ömrü boyunca aynı kalır; baytları değiştirmek id'yi değiştirmez.
- Home ve ticket: baytlar tarayıcıdan home'a doğrudan, `X-Ansekai-Ticket` başlığıyla gider; ticket 4 dakikada bir yenilenir.
- Erişim: `private`, `players` veya `public`.
- Yol (road): SDK'nın baytları nasıl taşıdığı (auto, http, websocket, webtransport); "Files" sekmesinde ayarlanır.
- Yerel yama ve yeniden yükleme: yükleme, silme ve değiştirme listeyi yerinde günceller; taşıma ve klasör değişikliği `version` sayacını artırıp listeyi yeniden çeker.

## Yeni gelen için okuma sırası

1. part-1 "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `page.tsx` (kısa).
3. `storage-settings.tsx`.
4. `file-browser.tsx`: önce tipler ve yardımcılar, sonra `useHome`, sonra `Files`, sonra diyaloglar.
5. "Dikkat edilmesi gerekenler", sonra ARCHITECTURE.tr.md.
