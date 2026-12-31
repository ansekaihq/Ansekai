# frontend-app-setup: kurulum sihirbazı (`/setup`)

## Bu modül nedir

Ansekai, kendi makinelerinde çalıştırdığın bir oyun backend'idir. Bu modül, yepyeni bir sunucunun **ilk ekranıdır**: `/setup` adresindeki adım adım küçük bir sihirbaz. `Ansekai/frontend/src/app/setup` içinde durur ve Next.js (React, App Router) ile yazılmıştır.

Bir sunucunun iki rolü olabilir:

- **main**: web sitesi, admin paneli ve hesap veritabanı olan sunucu. Sihirbaz burada ilk admin hesabını açar.
- **node**: sadece oyun çalıştıran, bir main'in ağına katılan ek sunucu. Sihirbaz sadece bir katılım kodu ve sunucunun adını sorar.

Sihirbaz her ekranda tek soru sorar. Son adıma kadar backend'e **hiçbir şey** göndermez. Sonra `POST /api/setup` çağırır.

Tsunagi (io_uring ağ motoru) ve Kura (nesne deposu) bu modülde kullanılmaz. Bu sadece bir web formudur.

## Sistemde nerede durur

```
tarayıcı --> proxy.ts (frontend/src) --> SetupPage (page.tsx) --> SetupForm (setup-form.tsx)
                                                                    |
                                   POST /api/setup  <---------------+  (finish / join)
                                   POST /api/account/email/code  <--+  (verify)
                                   POST /api/account/email  <-------+  (resend)
                                         |
                                         v
                           backend/src/site/site.cpp  (C++ backend)
```

- **Kim çağırır:** biri `/setup` açınca Next.js. Önce `proxy.ts` kimin görebileceğine karar verir (sadece bu makine, sadece kurulumdan önce). `robots.ts` `/setup` yolunu yasaklı olarak listeler.
- **Neyi çağırır:** yukarıdaki üç backend yolu, ayrıca `@/components/ui` içinden `Logo`, `Arrow`, `SwitchRow` ve `@/lib/i18n` içindeki metinler.

## Dosyalar

| Dosya | Ne içerir | Nereden okunur |
|---|---|---|
| `Ansekai/frontend/src/app/setup/page.tsx` | sayfa kabuğu: `metadata`, `SetupPage()`, `Setup()` | [part-1.md, page.tsx](part-1.md#ansekaifrontendsrcappsetuppagetsx--setup-sayfasının-kabuğu) |
| `Ansekai/frontend/src/app/setup/setup-form.tsx` | tüm sihirbaz: `Access`, `Role`, `Step` tipleri; `flows`, `welcome` sabitleri; `SetupForm({ needsToken })` bileşeni ve `go`, `chooseAccess`, `checkAdmin`, `finish`, `verify`, `resend`, `join`, `address` | [part-1.md, setup-form.tsx](part-1.md#ansekaifrontendsrcappsetupsetup-formtsx--tüm-sihirbaz-client-component) |
| `Ansekai/frontend/src/app/setup/setup.module.css` | sihirbazın stilleri (kart, adımlar, ilerleme noktaları, hareketli "Welcome" harfleri, seçenekler, adres kutusu) | [part-1.md, setup.module.css](part-1.md#ansekaifrontendsrcappsetupsetupmodulecss--sihirbazın-stilleri) |
| `Ansekai/frontend/src/app/setup/ARCHITECTURE.tr.md` | parçalar nasıl birleşir, akışlar, hatalar, güvenlik, tarifler | [ARCHITECTURE.tr.md](../../../frontend/src/app/setup/ARCHITECTURE.tr.md) |

part-1 içinde işe yarar başlıklar: [Baştan sona nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [Ayarlar, sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [Dikkat edilecek noktalar](part-1.md#dikkat-edilecek-noktalar), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

## Temel kavramlar

- **Step (adım)**: bir ekran. Main: `welcome, language, role, admin, access, verify, done`. Node: `welcome, language, role, node, done`.
- **Role (rol)**: `main` veya `node`.
- **Access (erişim)**: `local` (sadece bu makine) veya `public` (internet). Backend'e `public` boolean'ı olarak gider.
- **Landing**: sitenin herkese açık ön sayfası. Anahtarı, kullanıcı dokunana kadar erişim seçimini izler (`landingTouched`).
- **Ticket**: backend bir e-posta kodu yolladığında verdiği jeton. `verify` adımı onu kodla birlikte geri yollar.
- **adminPath**: backend'in döndürdüğü gizli admin paneli yolu. Son ekranda gösterilir.
- **Region (bölge)**: "Europe" gibi serbest metin, bu sunucunun bulunduğu yer. `games` adımında, bu sunucuda yeni oyun açılıp açılmayacağı sorusunun yanında yazılır, en sonda gönderilir.
- **Kurulum kodu (setup code)**: `install.sh`'ın yeni bir sunucu için yazdığı kod (`ANSEKAI_SETUP_TOKEN`). `role` adımında sorulur, onsuz kurulum bitmez.
- **Katılım kodu**: bir node'u main'in ağına bir kez ve bir saat içinde alan kod. Admin onu main'in Ağ sayfasında yapar.

## Yeni biri için okuma sırası

1. Bu README.
2. [part-1.md "Bu bölüm ne anlatıyor" ve "Baştan sona nasıl çalışır"](part-1.md#bu-bölüm-ne-anlatıyor).
3. Akışlar ve hatalar için [ARCHITECTURE.tr.md](../../../frontend/src/app/setup/ARCHITECTURE.tr.md).
4. `setup-form.tsx` dosyasını aç, `SetupForm()` fonksiyonunu part-1.md ile yan yana oku.
5. Değiştirmeden önce [Dikkat edilecek noktalar](part-1.md#dikkat-edilecek-noktalar) ve [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).
