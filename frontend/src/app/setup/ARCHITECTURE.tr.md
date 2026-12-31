# `frontend/src/app/setup` mimarisi

Fonksiyon fonksiyon ayrıntı: [guide/tr/frontend-app-setup/part-1.md](../../../../guide/tr/frontend-app-setup/part-1.md). İndeks: [README](../../../../guide/tr/frontend-app-setup/README.md).

## Parçalar

- `page.tsx`: server component. `Logo`'yu ve `Suspense` içinde, `getSite()` okuyup `<SetupForm needsToken/>` çizen `Setup`'ı çizer. State yok, kontrol yok.
- `setup-form.tsx`: client component (`"use client"`). Tüm state, tüm ekranlar, tüm `fetch` çağrıları burada.
- `setup.module.css`: stiller. `page.tsx` ve `setup-form.tsx` ayrıca `../login/login.module.css` dosyasını da kullanır.
- Klasör dışı: `frontend/src/proxy.ts` (`/setup` sayfasını kim açabilir), `frontend/src/lib/i18n` (metinler), `backend/src/site/site.cpp` (yollar).

```
proxy.ts --izin verir--> page.tsx --çizer--> setup-form.tsx --fetch--> backend site.cpp
                                              |  metinler: dictionaries[language].setup
                                              |  kullanır: Arrow, SwitchRow, Logo
```

## Veri akışları

Main:
```
welcome > language > role(+code) > games(+region) > admin > access > [verify] > done
                                                 |        |         |
                                    checkAdmin() |        | finish()| verify()
                                    (sadece yerel)|       v         v
                                                 |  POST /api/setup  POST /api/account/email/code
                                                 |   -> user.adminPath, code.ticket
                                                 |  resend(): POST /api/account/email {email,password}
```
Node:
```
welcome > language > role(+code) > games(+region) > node > done
                                                  | join(): POST /api/setup {token, role:"node", code, name, language, region, takesGames}
                                                  v  -> members (done ekranında gösterilir)
```
`finish` cevabında `code.ticket` yoksa sihirbaz `verify` adımını atlar ve `done`'a gider.

## State (durum)

Sadece `SetupForm` içindeki React `useState` (tarayıcı sekmesinin belleği). Bu modül localStorage veya cookie'ye bir şey yazmaz. Sayfa yenilenince kaybolur. Parola, sayfa kapanana kadar bellekte kalır (`resend` onu tekrar yollar). Gerçek veri (admin, `unlimited` gibi site ayarları) backend'in veritabanında saklanır.

## Thread ve kilitler

Yok. Tarayıcı olay döngüsünde çalışır. `pending`, çift gönderimi engeller (istek sürerken düğmeler kapalıdır).

## Hata ve toparlanma

- Ağ hatası veya JSON olmayan cevap: `body` `null` olur, kullanıcı `words.failed` görür ve tekrar gönderebilir.
- Bilinen hata kodları (`invalid_username`, `username_taken`, `invalid_password`, `invalid_email`) kullanıcıyı `admin` adımına döndürür; `invalid_region` `games`, `wrong_setup_token` ise `role` adımına döndürür. Diğer kodlar `words.errors[code]` veya `words.failed` gösterir.
- Ortada yenileme: state kaybolur, sihirbaz baştan başlar. Kurulum bitmişse `proxy.ts` başka yere yönlendirir.
- Son ekrandaki panoya kopyalama hatası ele alınmaz (`copied` sadece false kalır).

## Güvenlik sınırları

- Bu klasör "sadece bu makine, sadece kurulumdan önce" kuralı için proxy'ye ve backend'e güvenir. Sayfaya ulaşan herkes için sayfa çizilirdi.
- Tarayıcı kontrolleri (uzunluk, desen, eşleşen parolalar) sadece kolaylıktır; backend tekrar doğrular (bkz. `backend/tests/e2e/website.py`, `test_setup`).
- `ANSEKAI_SETUP_TOKEN` ayarlıysa backend kurulumu yalnızca bu kodla kabul eder; `/api/site` `setupToken` diyorsa sayfa onu sorar.
- Admin yolu backend'den gelir ve sadece son ekranda gösterilir.

## Performans sınırları

Küçük sayfa, yoklama yok, effect yok. Bir yolda en fazla üç istek. (unclear: kodda ölçülmüş sayı yok.)

## Testler

Bu klasör için frontend birim testi yok. Backend tarafını `backend/tests/e2e/website.py` (`test_setup`, `POST /api/setup` çağırır) ve `backend/tests/e2e/network.py` (node katılımı, `/api/setup` çağırır) kapsar. (unclear: `alerts.py` ve `latency.py` da setup'tan söz ediyor; ayrıntılı okunmadı.)

## Nasıl eklenir / değiştirilir

1. **Main'e yeni adım**: `flows.main` içine ekle, bir `step === "..."` bloğu ekle, `go(...)` ve geri düğmelerini bağla, `dictionaries[*].setup` içine metinleri ekle, alanı state'e ve `finish` gövdesine ekle, backend `site.cpp` içindeki `setup` fonksiyonunu güncelle. `welcome` ilk, `done` son kalmalı (`questions` = uzunluk eksi 2).
2. **Yeni hata kodu**: her dilde `errors` metni ekle; önceki bir adıma aitse `finish` içindeki `setStep("admin")`, `"games"` veya `"role"` koluna ekle.
3. **Yeni dil**: `@/lib/i18n` içinde `languages` ve `dictionaries`'e ekle.
4. **`access` adımına yeni anahtar**: bir `useState`, bir `SwitchRow` ve değeri `finish` gövdesine.
5. **Node katılımını değiştir**: `join` gövdesini ve `members` tipini düzenle; backend `members` döndürmeli.
