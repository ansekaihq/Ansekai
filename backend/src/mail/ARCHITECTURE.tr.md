# Mail modülünün mimarisi

Dosyalar: `backend/include/ansekai/mail/mail.hpp`, `backend/src/mail/mail.cpp`, tablo `mail_outbox` (`backend/migrations/047_mail_outbox.sql`). Fonksiyon ayrıntıları: [guide part-1](../../../guide/tr/backend-mail/part-1.md). Dizin: [README](../../../guide/tr/backend-mail/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kelimeler: Ansekai oyun backend platformudur; "main" merkezi sunucusudur (ana veritabanı ve panel); "template" bir mail türüdür.

## 1. Parçalar ve birbirleriyle konuşmaları

```
 istek thread'leri                       mail thread'i (main.cpp içinde jthread)
 -----------------                       ---------------------------------------
 mail::send / send_to_user               mail::run  (her 3 sn)
     |  INSERT                               |  current() config kopyası
     v                                       v
 [ mail_outbox ] <------- SELECT/UPDATE -- send_waiting
                                             |- content_of  (şablon başına metin, en/tr)
                                             |- message_of  (header + MIME)
                                             |    |- html_of, plain_of, attachment/picture
                                             '- deliver     (libcurl SMTP)
```

`mail.cpp` içindeki katmanlar: (1) içerik (`content_of`), (2) üretim (`html_of`, `plain_of`), (3) MIME (`message_of`, `attachment`, `picture`, `base64`, `wrapped`, `header_text`, `mailbox_header`, `address_of`), (4) gönderim ve kuyruk (`deliver`, `read_upload`, `send_waiting`, `run`). Herkese açık API sadece header'dır; gerisi anonim namespace içindedir.

## 2. Ana veri akışları

Gönderme (istek tarafı):
```
çağıran -> send(db, to, template, values)
            |- to içinde '@' yok      -> döner, hiçbir şey olmaz
            |- enabled() false        -> "mail off ..." loglanır, mail atılır
            '- INSERT mail_outbox (to_address, template, language = site::settings()->language, values)
               DB hatası -> sadece loglanır ("couldn't wait"), fırlatılmaz
send_to_user: id ile SELECT email, display_name -> email yok: döner -> "name" eklenir -> send
```

Kuyruk turu (thread tarafı):
```
send_waiting:
  SELECT id,to,template,language,values,attempts
    WHERE sent_at IS NULL AND next_at <= now() ORDER BY id LIMIT 20 (kBatch)
  her satır: values ayrıştır (bozuk JSON -> {}) -> content_of -> message_of -> deliver
     başarılı -> sent_at=now(), attempts+1, last_error=NULL
     hata     -> attempts+1, last_error=curl metni, next_at=now()+min(2^min(attempts,8),180) dk
  SİL: 30 günden önce gönderilmiş, veya 1 günden eski gönderilmemiş
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ömrü |
|---|---|---|
| Kuyruk ve geçmişi | `mail_outbox` tablosu (id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at; gönderilmemişler için kısmi indeks `mail_outbox_waiting`, `next_at` üzerinde) | veritabanı, yeniden başlatmadan etkilenmez |
| SMTP ayarları | global `server` (`std::optional<core::Config>`) | bellek, `configure` ile konur |
| Logo baytları | `picture` içindeki static map, `ANSEKAI_SOURCE_DIR "/mail/logo.png"` dosyasından bir kez okunur | çıkışa kadar bellekte; değiştirmek için yeniden başlatmak gerekir |
| Mail metni | anında üretilir | saklanmaz (sadece template, language, values saklanır) |

## 4. Thread'ler ve kilitler

- Tek gönderici thread vardır (`src/main.cpp` içinde `std::jthread`), `run` çalıştırır. Kendi bağlantısını kullanır: `db::thread_connection()`.
- İstek thread'leri `send` çağırır, kendi veritabanı nesnesiyle. SMTP'yi hiç beklemezler.
- `mutex`, `server`'ı korur (`configure` yazar, `current` kopya okur). `picture`'ın map'i için ayrı bir mutex'i vardır. `run` ayrıca `condition_variable_any::wait_for` için yerel bir mutex tutar.
- Bir turda mailler tek tek gider; yavaş sunucu bütün grubu geciktirir (mail başına `kTimeoutSeconds` = 20 sn).
- Satır kilidi (`FOR UPDATE SKIP LOCKED`) yok. (unclear: aynı veritabanında iki main sunucu olursa aynı mail iki kez gidebilir.)

## 5. Nasıl bozulur, nasıl toparlanır

- SMTP kapalı veya reddediyor: satır kalır, `last_error` yazılır, artan beklemeyle yeniden denenir (2, 4, 8 ... en çok 180 dakika), 1 gün sonra silinir.
- Süreç yeniden başlar: hiçbir şey kaybolmaz, satırlar veritabanındadır.
- Mail kapalı (`smtp_host` boş): `send` maili atar ve sadece loglar; eski satırlar bekler ama `run` turları atlar. Kapalıyken atılan mailler sonraya kuyruğa alınmaz.
- `send` içinde DB hatası: loglanır, yutulur (mail, haber verdiği işi bozmamalı). `send_to_user` içinde kullanıcı sorgusu try dışında olduğu için hatası çağırana ulaşır.
- `send_waiting` içinde fırlayan hata (örneğin `values` içinde `value("minutes", 10)` ile okunan yanlış JSON türü): `run` içinde yakalanır ve `mail failed: ...` diye yazılır; satır başına catch olmadığı için aynı satır sonraki turda yine seçilir. (unclear: bir çağıranın böyle değer üretip üretemeyeceği)
- Kapanış: `run`, `while (!wake.wait_for(lock, stop, kRound, [] { return false; }))` ile döner. (unclear: bu aşırı yükleme predicate değerini döndürür, o da hep false'tur; bu yüzden stop döngüyü kendiliğinden bitirmeyebilir; güvenmeden önce kapanışı doğrulayın.)

## 6. Güvenlik sınırları

- Güvendikleri: `to` adresi için çağıran (sadece `@` var mı bakar; (unclear: `send` satır sonlarını silmez)), `notice` ve `alert` metinleri için çağıran (çevrilmez), `client_address` için `request.peer` (sunucu koyar; burada yönlendirme header'ları okunmaz).
- Kontrol ettikleri: `header_text`, `\r` ve `\n` yerine boşluk koyar, konu header ekleyemez; `escape` bütün dinamik metni HTML'e karşı korur; `greeting_name` adı en çok 32 bayt, harf, rakam, boşluk, `-`, `'`, `_` ve ASCII dışı karakterlerle sınırlar; STARTTLS modunda TLS zorunludur (`CURLUSESSL_ALL`, sessiz düşüş yok); `values` istisnasız ayrıştırılır.
- SMTP parolası `core::Config` içindedir ve sadece `smtp_username` boş değilse kullanılır.

## 7. Performans sınırları

`kRound` 3 sn, tur başına `kBatch` 20, `kTimeoutSeconds` 20, `kMaxDelayMinutes` 180, `kGiveUpAfter` 1 gün, `kKeepSentFor` 30 gün. Yani en iyi durumda 3 saniyede yaklaşık 20 mail; her mail için ayrı bir curl bağlantısı açılır.

## 8. Nasıl test edilir

Bu modül için C++ birim test dosyası yok. (unclear: `backend/tests` içinde `mail.cpp`'yi doğrudan test eden bir şey yok; `backend/tests/auth_test.cpp` sadece `normalize_email` test eder.) Uçtan uca testler `backend/tests/e2e/harness.py` içindeki sahte SMTP sunucusunu kullanır (`FakeSmtp`, `mails`, `mail_to`, `mail_text`; port `SMTP_PORT`). `mail_to`, `accounts.py`, `website.py`, `alerts.py`, `billing.py`, `security.py`, `server_code.py` içinde kullanılır. `billing.py` ayrıca `notice` şablonlu `mail_outbox` satırlarını sayar. Bkz. `backend/tests/ARCHITECTURE.md`.

## 9. Nasıl eklenir veya değiştirilir

1. Yeni mail türü: `mail.hpp` içindeki `templates` altına `kMyThing = "my_thing"` ekleyin; `content_of` içinde son `else`'ten önce yeni bir `else if` dalı yazın (konu, title, lines (ilki selamlama), facts, button/link, note; İngilizce ve Türkçe); olayın olduğu yerde `mail::send` veya `send_to_user` çağırın. `mail_to(address, "my_thing")` ile bir e2e kontrolü ekleyin.
2. Görünüm: `html_of` / `plain_of` değiştirin; dinamik parçalarda `escape` kalsın.
3. Yeniden deneme: `mail.cpp` başındaki sabitleri veya `send_waiting` içindeki `minutes` formülünü değiştirin.
4. Yeni dil: `content_of`, `tr = language == "tr"` üçlü ifadeleri kullanır; bunları bir tabloya çevirin, `html_of` alt bilgisini ve `send`'i güncelleyin.
5. SMTP modu: `deliver` ve `core/config.hpp` içindeki config alanlarını değiştirin.
6. Tablo değişikliği: yeni bir migration ekleyin; `047_mail_outbox.sql` dosyasını asla düzenlemeyin.
