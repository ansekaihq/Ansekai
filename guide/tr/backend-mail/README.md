# backend-mail: modül dizini

## Bu modül nedir

Ansekai bir oyun backend platformudur: geliştiriciler oyunlarını onunla yapar ve "panel" denen bir web sitesinden yönetir. Bu modül platformun e-postalarını gönderir: giriş kodları, hoş geldin mailleri, güvenlik bildirimleri, plan değişiklikleri, yöneticilere giden uyarılar. Bir oyunun oyuncularına giden mailleri başka bir modüldür, [backend-game-mail](../backend-game-mail/README.md): onlar geliştiricinin mail hesaplarından ya da Amazon SES üzerinden bizim bir adresimizden gider.

Modül küçüktür: iki dosya var. `backend/include/ansekai/mail/mail.hpp` (herkese açık header) ve `backend/src/mail/mail.cpp` (bütün kod).

Akılda tutulacak tek fikir şu: **bir istek mail sunucusuyla hiç konuşmaz.** Mail göndermek isteyen kod `mail::send` çağırır. O da sadece `mail_outbox` tablosuna bir satır yazar. Arka plandaki dört thread (`mail::run` başlatır) bekleyen satırları kodlardan başlayarak alır, maili hazırlar ve libcurl ile SMTP (standart mail protokolü) üzerinden yollar. İş yokken 3 saniyede bir yeniden bakarlar. Gönderim başarısız olursa satır kalır ve giderek uzayan bekleme süreleriyle tekrar denenir. Bir gün sonra vazgeçilir. Kuyruk veritabanında olduğu için sunucu yeniden başlasa bile hiçbir şey kaybolmaz.

## Sistemin neresinde durur

Kelimeler: "main", ana veritabanına ve panele sahip merkezi Ansekai sunucusudur. "Template" (şablon), bir mail türüdür (örneğin `welcome`).

```
çağıranlar: auth, games, billing, usage, site (ön kayıt, uyarı, plan isteği, kullanıcılar, notify)
            jams (hediyeler, bir jam'in sonu), game_mail (deneme alanlar, limitler, durdurulan mailler)
        |  mail::send / mail::send_to_user
        v
   mail_outbox tablosu  (veritabanı)
        ^
        |  satırları alır + günceller, en geç 3 sn'de bir
   mail::run'ın 4 göndericisi (src/main.cpp içinde başlar)
        |  libcurl
        v
   SMTP sunucusu (core::Config içinde ayarlanır)
```

- Kim çağırır: `src/main.cpp` (`configure`, `run`), `src/auth/codes.cpp` (`enabled`, `send`), `src/auth/routes.cpp` (`send`, `send_to_user`, `client_address`), `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/billing/billing.cpp`, `src/site/pre_registrations.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp`, `src/jams/jams.cpp`, `src/jams/gifts.cpp`, `src/game_mail/routes.cpp` (bir oyunun mail hesabının değiştiğini sahibe söyler), `src/game_mail/testers.cpp`, `src/game_mail/post_routes.cpp`, `src/game_mail/post.cpp` (ve bölüm dosyasına göre `src/site/alerts.cpp`, `src/site/notify.cpp`).
- Neyi çağırır: `core::Config` (SMTP ayarları), `db::Database` ve `db::thread_connection()`, `site::settings()` (sitenin dili), `auth::random_token` ve `auth::codes::kSignUp`, libcurl.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/mail/mail.hpp` | Şablon adı sabitleri ve herkese açık fonksiyonlar `configure`, `enabled`, `send`, `send_to_user`, `client_address`, `run` | [part-1.md](part-1.md#dosyalar), sabitler: [namespace templates](part-1.md#namespace-templates-sabitler) |
| `backend/src/mail/mail.cpp` | Şablon başına metin (`content_of`), HTML ve düz metin, MIME paketleme, SMTP gönderimi, kuyruk döngüsü | [part-1.md](part-1.md#struct-content), [send_waiting](part-1.md#bool-send_waitingdatabase-database-const-config-config-bool-oldest), [run](part-1.md#ansekaimailrun) |
| `backend/migrations/047_mail_outbox.sql` | `mail_outbox` tablosu ve `mail_outbox_waiting` indeksi; `166_codes_and_mail_order.sql` buna `priority` ve `expires_at` ekler ve indeksi yeniden kurar | [ayarlar tablosu](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| `backend/mail/logo.png` | HTML mailin içinde gösterilen isteğe bağlı logo | [picture](part-1.md#const-stdstring-pictureconst-stdstring-name) |

Diğer belgeler: [ARCHITECTURE.tr.md](../../../backend/src/mail/ARCHITECTURE.tr.md) (parçalar birlikte nasıl çalışır), [part-1.md](part-1.md) (her fonksiyon ayrıntılı), [Isıran şeyler](part-1.md#isıran-şeyler), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

## Temel kavramlar

- Outbox: kuyruk olarak kullanılan bir veritabanı tablosu. `send` ekler, gönderici thread'ler yollar.
- Öncelik: önce hesapların kodları (0), sonra kaydın beklediği mailler (1), sonra gerisi (2).
- Alma (claim): bir gönderici aldığı satırların `next_at` değerini 5 dakika ileri taşır, diğerleri onları atlar.
- Son kullanma: süresi dolan kod artık gönderilmez (`expires_at`).
- Template: `mail::templates` içindeki bir ad. `content_of`, ad ve değerlerden konu ve metni üretir (İngilizce veya Türkçe).
- Values: şablonu dolduran küçük JSON nesnesi (kod, saat, oyun adı...).
- Content: mail HTML veya metne dönüşmeden önce onu tutan struct.
- Yeniden deneme: hatadan sonraki bekleme `min(2^min(attempts,8), 180)` dakikadır.
- Vazgeçme: 1 günden eski gönderilmemiş satırlar ve süresi dolan kodlar silinir, gönderilmiş satırlar 30 gün tutulur.
- Mail kapalı: `smtp_host` boşken `send` sadece log yazar ve maili atar.
- Header güvenliği: `header_text` satır sonlarını siler, `escape` HTML'i korur, `greeting_name` görünen adı süzer.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra [part-1.md](part-1.md) dosyasının ilk bölümleri ("Bu bölüm nedir", "Baştan sona nasıl çalışır").
2. `mail.hpp`: şablonlar ve altı herkese açık fonksiyon.
3. `mail.cpp` içinde `send`, `send_to_user`, sonra `send_waiting`, `send_all` ve `run`: kuyruk.
4. `content_of`, sonra `html_of`, `message_of`, `deliver`: mailin kendisi.
5. Hatalar, güvenlik ve "nasıl eklenir" tarifleri için [ARCHITECTURE.tr.md](../../../backend/src/mail/ARCHITECTURE.tr.md).
