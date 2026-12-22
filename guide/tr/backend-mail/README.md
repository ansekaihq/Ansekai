# backend-mail: modül dizini

## Bu modül nedir

Ansekai bir oyun backend platformudur: geliştiriciler oyunlarını onunla yapar ve "panel" denen bir web sitesinden yönetir. Bu modül platformun e-postalarını gönderir: giriş kodları, hoş geldin mailleri, güvenlik bildirimleri, plan değişiklikleri, yöneticilere giden uyarılar.

Modül küçüktür: iki dosya var. `backend/include/ansekai/mail/mail.hpp` (herkese açık header) ve `backend/src/mail/mail.cpp` (bütün kod).

Akılda tutulacak tek fikir şu: **bir istek mail sunucusuyla hiç konuşmaz.** Mail göndermek isteyen kod `mail::send` çağırır. O da sadece `mail_outbox` tablosuna bir satır yazar. Arka plandaki bir thread (`mail::run`) her 3 saniyede uyanır, bekleyen satırları alır, maili hazırlar ve libcurl ile SMTP (standart mail protokolü) üzerinden yollar. Gönderim başarısız olursa satır kalır ve giderek uzayan bekleme süreleriyle tekrar denenir. Bir gün sonra vazgeçilir. Kuyruk veritabanında olduğu için sunucu yeniden başlasa bile hiçbir şey kaybolmaz.

## Sistemin neresinde durur

Kelimeler: "main", ana veritabanına ve panele sahip merkezi Ansekai sunucusudur. "Template" (şablon), bir mail türüdür (örneğin `welcome`).

```
çağıranlar: auth, games, billing, usage, site (ön kayıt, uyarı, plan isteği, kullanıcılar, notify)
        |  mail::send / mail::send_to_user
        v
   mail_outbox tablosu  (veritabanı)
        ^
        |  her 3 sn okunur + güncellenir
   mail::run thread'i (src/main.cpp içinde başlar)
        |  libcurl
        v
   SMTP sunucusu (core::Config içinde ayarlanır)
```

- Kim çağırır: `src/main.cpp` (`configure`, `run`), `src/auth/codes.cpp` (`enabled`, `send`), `src/auth/routes.cpp` (`send`, `send_to_user`, `client_address`), `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/billing/billing.cpp`, `src/site/pre_registrations.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp` (ve bölüm dosyasına göre `src/site/alerts.cpp`, `src/site/notify.cpp`).
- Neyi çağırır: `core::Config` (SMTP ayarları), `db::Database` ve `db::thread_connection()`, `site::settings()` (sitenin dili), `auth::random_token` ve `auth::codes::kSignUp`, libcurl.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/mail/mail.hpp` | Şablon adı sabitleri ve herkese açık fonksiyonlar `configure`, `enabled`, `send`, `send_to_user`, `client_address`, `run` | [part-1.md](part-1.md#dosyalar), sabitler: [namespace templates](part-1.md#namespace-templates-sabitler) |
| `backend/src/mail/mail.cpp` | Şablon başına metin (`content_of`), HTML ve düz metin, MIME paketleme, SMTP gönderimi, kuyruk döngüsü | [part-1.md](part-1.md#struct-content), [send_waiting](part-1.md#void-send_waitingdatabase-database-const-config-config), [run](part-1.md#ansekaimailrun) |
| `backend/migrations/047_mail_outbox.sql` | `mail_outbox` tablosu ve `mail_outbox_waiting` indeksi | [ayarlar tablosu](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| `backend/mail/logo.png` | HTML mailin içinde gösterilen isteğe bağlı logo | [picture](part-1.md#const-stdstring-pictureconst-stdstring-name) |

Diğer belgeler: [ARCHITECTURE.tr.md](../../../backend/src/mail/ARCHITECTURE.tr.md) (parçalar birlikte nasıl çalışır), [part-1.md](part-1.md) (her fonksiyon ayrıntılı), [Isıran şeyler](part-1.md#isıran-şeyler), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

## Temel kavramlar

- Outbox: kuyruk olarak kullanılan bir veritabanı tablosu. `send` ekler, thread gönderir.
- Template: `mail::templates` içindeki bir ad. `content_of`, ad ve değerlerden konu ve metni üretir (İngilizce veya Türkçe).
- Values: şablonu dolduran küçük JSON nesnesi (kod, saat, oyun adı...).
- Content: mail HTML veya metne dönüşmeden önce onu tutan struct.
- Yeniden deneme: hatadan sonraki bekleme `min(2^min(attempts,8), 180)` dakikadır.
- Vazgeçme: 1 günden eski gönderilmemiş satırlar silinir, gönderilmiş satırlar 30 gün tutulur.
- Mail kapalı: `smtp_host` boşken `send` sadece log yazar ve maili atar.
- Header güvenliği: `header_text` satır sonlarını siler, `escape` HTML'i korur, `greeting_name` görünen adı süzer.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra [part-1.md](part-1.md) dosyasının ilk bölümleri ("Bu bölüm nedir", "Baştan sona nasıl çalışır").
2. `mail.hpp` (62 satır): şablonlar ve altı herkese açık fonksiyon.
3. `mail.cpp` içinde `send`, `send_to_user`, sonra `send_waiting` ve `run`: kuyruk.
4. `content_of`, sonra `html_of`, `message_of`, `deliver`: mailin kendisi.
5. Hatalar, güvenlik ve "nasıl eklenir" tarifleri için [ARCHITECTURE.tr.md](../../../backend/src/mail/ARCHITECTURE.tr.md).
